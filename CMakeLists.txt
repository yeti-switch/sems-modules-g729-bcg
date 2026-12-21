cmake_minimum_required(VERSION 3.22)

# C (bcg729, dispatcher, tools, tests): gcc, the codec builds are tuned and benchmarked with it.
# C++ (g729.cpp, the only code including sems headers): clang++ and C++20, as sems itself is
# built; the sems headers do not compile with gcc.
set(CMAKE_C_COMPILER gcc CACHE STRING "c compiler" FORCE)
set(CMAKE_CXX_COMPILER clang++ CACHE STRING "c++ compiler" FORCE)

project(g729-bcg C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(G729BCG_BUILD_TESTS "Build bcg729 conformance tests" OFF)

if(NOT SEMS_CMAKE_DIR)
	set(SEMS_CMAKE_DIR /usr/share/cmake/sems)
endif()
list(APPEND CMAKE_MODULE_PATH ${SEMS_CMAKE_DIR})
find_package(SEMS REQUIRED)

# debian/changelog is not kept in git: debian/gen-changelog.sh writes it from the history.
# module.rules.txt takes the module version from it (= the package version): written when missing
if(NOT EXISTS ${CMAKE_SOURCE_DIR}/debian/changelog)
	execute_process(COMMAND sh ${CMAKE_SOURCE_DIR}/debian/gen-changelog.sh RESULT_VARIABLE rc)
	if(NOT rc EQUAL 0)
		message(FATAL_ERROR "debian/gen-changelog.sh failed: debian/changelog is generated from git")
	endif()
endif()

# bcg729 from third_party/bcg729 (git subtree), built once per x86-64 level
# and linked statically; the module picks a variant at load time.
include(${CMAKE_SOURCE_DIR}/cmake/bcg729.cmake)

# SYSTEM: no warnings from the sems headers and the third party ones they include
include_directories(SYSTEM ${SEMS_INCLUDE_DIRS})

# libconfuse, for the module's section in sems.conf: the static copy sems itself is built with
# (sems-external-libs-dev: /usr/include/sems/third, /usr/lib/sems/third), linked into the module
# with its symbols hidden. SEMS_THIRD_PREFIX: where that package is (default /usr)
if(NOT SEMS_THIRD_PREFIX)
	set(SEMS_THIRD_PREFIX /usr)
endif()
find_path(CONFUSE_INCLUDE_DIR confuse.h PATHS ${SEMS_THIRD_PREFIX}/include/sems/third NO_DEFAULT_PATH)
find_library(CONFUSE_LIBRARY libconfuse.a PATHS ${SEMS_THIRD_PREFIX}/lib/sems/third NO_DEFAULT_PATH)
if(NOT CONFUSE_INCLUDE_DIR OR NOT CONFUSE_LIBRARY)
	message(FATAL_ERROR "libconfuse of sems-external-libs-dev not found in ${SEMS_THIRD_PREFIX}: "
		"install sems-external-libs-dev, or set SEMS_THIRD_PREFIX")
endif()
# confuse.h alone: that directory has the headers of other libraries sems bundles too (spandsp...),
# which must not take the place of the module's own
configure_file(${CONFUSE_INCLUDE_DIR}/confuse.h ${CMAKE_BINARY_DIR}/confuse-include/confuse.h COPYONLY)
set(CONFUSE_INCLUDE_DIR ${CMAKE_BINARY_DIR}/confuse-include)
include_directories(${CMAKE_SOURCE_DIR} ${BCG729_DIR}/include)
add_definitions(-DBCG729_STATIC)

set(g729bcg_SRCS g729.cpp)
set(sems_module_name g729bcg)
set(sems_module_libs bcg729_dispatch ${CONFUSE_LIBRARY})
include(${SEMS_CMAKE_DIR}/module.rules.txt)
# the defines sems itself is built with (LOG_BUFFER_LEN among others): the sems headers
# must see the same ones; only for the module, not for the bcg729 C code
target_compile_options(sems_${sems_module_name}_obj PRIVATE ${SEMS_CFLAGS_OTHER})
target_include_directories(sems_g729bcg_obj BEFORE PRIVATE ${CONFUSE_INCLUDE_DIR})
# libconfuse kept out of the dynamic symbol table: sems has its own copy
target_link_options(sems_g729bcg PRIVATE "LINKER:--exclude-libs,libconfuse.a")

# installed in plug-in/sems-modules-g729-bcg/, not plug-in/, as every codec module package; sems loads it
# with module "sems-modules-g729-bcg/g729bcg" {}. module.rules.txt installs to plug-in/ (fixed): move it
# from there, right after
install(CODE "
	set(dir \"\$ENV{DESTDIR}${SEMS_EXEC_PREFIX}/${SEMS_LIBDIR}/sems/plug-in\")
	file(MAKE_DIRECTORY \"\${dir}/sems-modules-g729-bcg\")
	file(RENAME \"\${dir}/${sems_module_name}.so\" \"\${dir}/sems-modules-g729-bcg/${sems_module_name}.so\")
	message(STATUS \"Moved to: \${dir}/sems-modules-g729-bcg/${sems_module_name}.so\")
")

# codec benchmark / channel capacity estimation, installed with the module
find_package(Threads REQUIRED)
add_executable(sems-bcg729-bench tools/sems-bcg729-bench.c)
target_include_directories(sems-bcg729-bench PRIVATE ${CMAKE_SOURCE_DIR}/tools)
target_link_libraries(sems-bcg729-bench bcg729_dispatch Threads::Threads m)
install(TARGETS sems-bcg729-bench RUNTIME DESTINATION bin)

if(G729BCG_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
