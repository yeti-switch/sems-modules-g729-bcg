# bcg729 tests, enabled with -DG729BCG_BUILD_TESTS=ON
#
#   bcg729_itu_<v>      ITU-T test vectors through every encoder/decoder block of
#                       variant <v> (bcg729's own test campaign), must be bit-exact;
#                       'plain' is a build without any SIMD code paths
#   bcg729_variants     all variants must produce output identical to base
#   bcg729_decoder_lengths  the decoder never reads past the payload length (ASan)
#   bcg729_bitstream_ref  bitstream identical to upstream bcg729 on inputs that the
#                       ITU vectors do not cover (data/)
#   g729bcg_module      the module as sems calls it: variant selection, encode and
#                       decode of every input size within the buffers sems allocates
#
# Tests of variants the CPU cannot run are reported as skipped.

find_package(Perl REQUIRED)

# ITU-T test vectors used by bcg729 upstream, see third_party/bcg729/test/testCampaignAll.cmake
set(PATTERNS_ZIP ${CMAKE_CURRENT_SOURCE_DIR}/bcg729-patterns-v1.1.2.zip)
set(PATTERNS_SHA256 e63ab0f627946b56d967b220485c7c69d076a469674f14639089fe0770afc9d7)
set(PATTERNS_DIR ${CMAKE_CURRENT_BINARY_DIR}/patterns)

file(SHA256 ${PATTERNS_ZIP} sha)
if(NOT sha STREQUAL PATTERNS_SHA256)
	message(FATAL_ERROR "${PATTERNS_ZIP}: SHA256 mismatch (${sha})")
endif()
if(NOT EXISTS ${PATTERNS_DIR}/.extracted-${PATTERNS_SHA256})
	file(REMOVE_RECURSE ${PATTERNS_DIR})
	file(ARCHIVE_EXTRACT INPUT ${PATTERNS_ZIP} DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
	file(TOUCH ${PATTERNS_DIR}/.extracted-${PATTERNS_SHA256})
endif()

add_executable(bcg729_impl_supported impl_supported.c)
target_link_libraries(bcg729_impl_supported bcg729_dispatch)

# blocks checked by testCampaign; each needs <block>Test built from test/src
set(ITU_BLOCKS
	preProcessing computeLP LP2LSPConversion LSPQuantization computeWeightedSpeech
	findOpenLoopPitchDelay adaptativeCodebookSearch computeAdaptativeCodebookGain
	fixedCodebookSearch gainQuantization encoder
	decodeLSP interpolateqLSPAndConvert2LP decodeAdaptativeCodeVector decodeFixedCodeVector
	decodeGains LPSynthesisFilter postFilter postProcessing decoder CNGdecoder)

set(UPSTREAM_TEST ${BCG729_DIR}/test)

# 'plain': no SIMD code paths at all, checks the C fallbacks used on other architectures
add_library(bcg729_plain STATIC ${BCG729_SRCS})
target_compile_options(bcg729_plain PRIVATE -O3)
target_compile_definitions(bcg729_plain PUBLIC BCG729_STATIC BCG729_NO_SIMD PRIVATE HAVE_CONFIG_H)
target_include_directories(bcg729_plain
	PUBLIC ${BCG729_DIR}/include
	PRIVATE ${BCG729_DIR}/src ${BCG729_CONFIG_DIR})

foreach(v plain ${BCG729_VARIANTS})
	set(bindir ${CMAKE_CURRENT_BINARY_DIR}/itu_${v})
	foreach(block ${ITU_BLOCKS})
		set(t itu_${v}_${block})
		add_executable(${t} ${UPSTREAM_TEST}/src/${block}Test.c ${UPSTREAM_TEST}/src/testUtils.c)
		target_include_directories(${t} PRIVATE ${BCG729_DIR}/src ${BCG729_CONFIG_DIR})
		target_compile_definitions(${t} PRIVATE HAVE_CONFIG_H)
		target_link_libraries(${t} bcg729_${v} m)
		set_target_properties(${t} PROPERTIES
			OUTPUT_NAME ${block}Test
			# $<1:> keeps multi-config generators from adding a /<config> subdirectory:
			# testCampaign runs ./<block>Test
			RUNTIME_OUTPUT_DIRECTORY $<1:${bindir}>)
	endforeach()
	configure_file(${UPSTREAM_TEST}/testCampaign.cmake ${bindir}/testCampaign COPYONLY)
	file(CREATE_LINK ${PATTERNS_DIR} ${bindir}/patterns SYMBOLIC)

	add_test(NAME bcg729_itu_${v}
		COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/run_campaign.sh
			$<TARGET_FILE:bcg729_impl_supported> ${v} ${PERL_EXECUTABLE}
		WORKING_DIRECTORY ${bindir})
	# block tests write their .out files next to the shared patterns
	set_tests_properties(bcg729_itu_${v} PROPERTIES
		SKIP_RETURN_CODE 77
		RESOURCE_LOCK bcg729_patterns)
endforeach()

# payload length handling of the decoder, under AddressSanitizer when available
# checked per language: C is built with gcc, C++ with clang++, each needs its own runtime
include(CheckCSourceCompiles)
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address")
set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address")
check_c_source_compiles("int main(void) { return 0; }" HAVE_ASAN)
check_cxx_source_compiles("int main() { return 0; }" HAVE_ASAN_CXX)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
add_library(bcg729_checked STATIC ${BCG729_SRCS})
target_compile_options(bcg729_checked PRIVATE -O1 -g)
target_compile_definitions(bcg729_checked PUBLIC BCG729_STATIC PRIVATE HAVE_CONFIG_H)
target_include_directories(bcg729_checked
	PUBLIC ${BCG729_DIR}/include
	PRIVATE ${BCG729_DIR}/src ${BCG729_CONFIG_DIR})
add_executable(bcg729_decoder_lengths decoder_lengths.c)
target_link_libraries(bcg729_decoder_lengths bcg729_checked m)
if(HAVE_ASAN)
	target_compile_options(bcg729_checked PUBLIC -fsanitize=address -fno-omit-frame-pointer)
	target_link_options(bcg729_checked PUBLIC -fsanitize=address)
else()
	message(WARNING "AddressSanitizer not available: bcg729_decoder_lengths only checks for crashes")
endif()
add_test(NAME bcg729_decoder_lengths COMMAND bcg729_decoder_lengths)

# the module (g729.cpp) driven through its amci exports, built against a sems stub
# (sems_stub/log.h) instead of libsems
add_executable(g729bcg_module_test module_test.cpp ${CMAKE_SOURCE_DIR}/g729.cpp)
# the stub header takes precedence over the sems one of the same name
target_include_directories(g729bcg_module_test BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/sems_stub)
# the defines sems itself is built with (LOG_BUFFER_LEN among others), as for the module
target_compile_options(g729bcg_module_test PRIVATE ${SEMS_CFLAGS_OTHER})
target_link_libraries(g729bcg_module_test bcg729_dispatch ${CONFUSE_LIBRARY})
target_include_directories(g729bcg_module_test BEFORE PRIVATE ${CONFUSE_INCLUDE_DIR})
if(HAVE_ASAN_CXX)
	target_compile_options(g729bcg_module_test PRIVATE -fsanitize=address -fno-omit-frame-pointer)
	target_link_options(g729bcg_module_test PRIVATE -fsanitize=address)
else()
	message(WARNING "AddressSanitizer not available for C++: g729bcg_module only checks the guard bytes")
endif()
add_test(NAME g729bcg_module COMMAND g729bcg_module_test)
set_tests_properties(g729bcg_module PROPERTIES ENVIRONMENT ASAN_OPTIONS=detect_leaks=0)

# bitstream of every variant against upstream bcg729 on inputs the ITU vectors do not reach
add_executable(bcg729_bitstream_ref bitstream_ref.c)
target_link_libraries(bcg729_bitstream_ref bcg729_dispatch)
add_test(NAME bcg729_bitstream_ref COMMAND bcg729_bitstream_ref
	${CMAKE_CURRENT_SOURCE_DIR}/data/phi_scaling.pcm ${CMAKE_CURRENT_SOURCE_DIR}/data/phi_scaling.bit)

add_executable(bcg729_variants_equal variants_equal.c)
target_include_directories(bcg729_variants_equal PRIVATE ${CMAKE_SOURCE_DIR}/tools)
target_link_libraries(bcg729_variants_equal bcg729_dispatch m)
file(GLOB SPEECH_PCM ${PATTERNS_DIR}/decoder/*.pcm)
add_test(NAME bcg729_variants COMMAND bcg729_variants_equal ${SPEECH_PCM})
# its input is rewritten by the decoder block test of every bcg729_itu_* run
set_tests_properties(bcg729_variants PROPERTIES RESOURCE_LOCK bcg729_patterns)
