# Builds bcg729 from third_party/bcg729 in several variants, one per x86-64
# micro-architecture level, so the module can pick the best one at runtime.
#
# For every variant <v> this defines:
#   bcg729_<v>          static library with the plain bcg729 API and internal
#                       symbols (used by conformance tests)
#   bcg729_<v>.o        relocatable object with all internals localized and the
#                       public API renamed to <function>_<v> (linked into the module)
#
# Outputs:
#   BCG729_VARIANTS        list of built variant names
#   BCG729_VARIANT_OBJECTS list of the renamed objects
#   bcg729_variants        target producing libbcg729_variants.a (all renamed objects)
#   bcg729_dispatch        static library selecting a variant at runtime; linking
#                          it brings in all variants without exporting any of them

set(BCG729_DIR ${CMAKE_CURRENT_LIST_DIR}/../third_party/bcg729)
get_filename_component(BCG729_DIR ${BCG729_DIR} ABSOLUTE)

file(GLOB BCG729_SRCS CONFIGURE_DEPENDS ${BCG729_DIR}/src/*.c)
if(NOT BCG729_SRCS)
	message(FATAL_ERROR "bcg729 sources not found in ${BCG729_DIR}/src")
endif()

# src/typedef.h includes config.h, which only needs to exist
set(BCG729_CONFIG_DIR ${CMAKE_BINARY_DIR}/bcg729)
# file(CONFIGURE) leaves the file (and its mtime) alone when unchanged: no rebuild on re-configure
file(CONFIGURE OUTPUT ${BCG729_CONFIG_DIR}/config.h CONTENT "#define BCG729_STATIC 1\n" @ONLY)

set(BCG729_API
	initBcg729EncoderChannel closeBcg729EncoderChannel bcg729Encoder bcg729GetRFC3389Payload
	initBcg729DecoderChannel closeBcg729DecoderChannel bcg729Decoder)

# variant name -> -march value; base is always first and always built
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
	set(BCG729_VARIANT_LIST base:x86-64 sse42:x86-64-v2 avx2:x86-64-v3)
else()
	set(BCG729_VARIANT_LIST base:)
endif()

find_program(BCG729_LD NAMES ${CMAKE_LINKER} ld REQUIRED)
if(CMAKE_OBJCOPY)
	set(BCG729_OBJCOPY ${CMAKE_OBJCOPY})
else()
	find_program(BCG729_OBJCOPY objcopy REQUIRED)
endif()

set(BCG729_VARIANTS)
set(BCG729_VARIANT_OBJECTS)

foreach(entry ${BCG729_VARIANT_LIST})
	string(REPLACE ":" ";" entry ${entry})
	list(GET entry 0 v)
	list(LENGTH entry n)
	set(march)
	if(n GREATER 1)
		list(GET entry 1 march)
	endif()

	add_library(bcg729_${v} STATIC ${BCG729_SRCS})
	set_target_properties(bcg729_${v} PROPERTIES
		POSITION_INDEPENDENT_CODE ON
		C_VISIBILITY_PRESET hidden)
	# -fno-lto: objects are merged with ld -r, which needs real machine code
	target_compile_options(bcg729_${v} PRIVATE -O3 -fno-lto)
	if(march)
		target_compile_options(bcg729_${v} PRIVATE -march=${march})
	endif()
	target_compile_definitions(bcg729_${v} PUBLIC BCG729_STATIC PRIVATE HAVE_CONFIG_H)
	target_include_directories(bcg729_${v}
		PUBLIC ${BCG729_DIR}/include
		PRIVATE ${BCG729_DIR}/src ${BCG729_CONFIG_DIR})

	set(obj ${CMAKE_BINARY_DIR}/bcg729_${v}.o)
	set(keep ${CMAKE_BINARY_DIR}/bcg729_${v}.keep)
	set(keep_content)
	set(redefine)
	foreach(sym ${BCG729_API})
		string(APPEND keep_content "${sym}_${v}\n")
		list(APPEND redefine --redefine-sym ${sym}=${sym}_${v})
	endforeach()
	file(CONFIGURE OUTPUT ${keep} CONTENT "${keep_content}" @ONLY)

	add_custom_command(OUTPUT ${obj}
		COMMAND ${BCG729_LD} -r --whole-archive $<TARGET_FILE:bcg729_${v}> -o ${obj}
		# two passes: GNU objcopy and llvm-objcopy differ on whether --keep-global-symbols
		# sees the names before or after --redefine-sym in a single invocation
		COMMAND ${BCG729_OBJCOPY} ${redefine} ${obj}
		COMMAND ${BCG729_OBJCOPY} --keep-global-symbols=${keep} ${obj}
		DEPENDS bcg729_${v} ${keep}
		COMMENT "Creating bcg729 variant ${v}"
		VERBATIM)

	list(APPEND BCG729_VARIANTS ${v})
	list(APPEND BCG729_VARIANT_OBJECTS ${obj})
endforeach()

set(BCG729_VARIANTS_LIB ${CMAKE_BINARY_DIR}/libbcg729_variants.a)
add_custom_command(OUTPUT ${BCG729_VARIANTS_LIB}
	COMMAND ${CMAKE_COMMAND} -E rm -f ${BCG729_VARIANTS_LIB}
	COMMAND ${CMAKE_AR} rcs ${BCG729_VARIANTS_LIB} ${BCG729_VARIANT_OBJECTS}
	DEPENDS ${BCG729_VARIANT_OBJECTS}
	VERBATIM)
add_custom_target(bcg729_variants DEPENDS ${BCG729_VARIANTS_LIB})

add_library(bcg729_dispatch STATIC ${CMAKE_CURRENT_LIST_DIR}/../bcg729_dispatch.c)
set_target_properties(bcg729_dispatch PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(bcg729_dispatch PUBLIC
	${CMAKE_CURRENT_LIST_DIR}/.. ${BCG729_DIR}/include)
target_compile_definitions(bcg729_dispatch PUBLIC BCG729_STATIC)
foreach(v ${BCG729_VARIANTS})
	string(TOUPPER ${v} V)
	target_compile_definitions(bcg729_dispatch PRIVATE BCG729_HAVE_${V})
endforeach()
add_dependencies(bcg729_dispatch bcg729_variants)
target_link_libraries(bcg729_dispatch INTERFACE ${BCG729_VARIANTS_LIB})
# keep bcg729 symbols out of the dynamic symbol table of whatever links this
target_link_options(bcg729_dispatch INTERFACE
	"LINKER:--exclude-libs,libbcg729_dispatch.a:libbcg729_variants.a")

message(STATUS "bcg729 variants: ${BCG729_VARIANTS}")
