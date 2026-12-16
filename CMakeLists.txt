cmake_minimum_required(VERSION 3.13)
project(g729-bcg C CXX)

set(SEMS_CMAKE_DIR /usr/share/cmake/sems)
list(APPEND CMAKE_MODULE_PATH ${SEMS_CMAKE_DIR})
find_package(SEMS REQUIRED)

# bcg729 is built from the git submodule and linked statically into the module.
# Its own CMakeLists.txt is not used: it would install the library, headers and
# pkg-config files into the package and write bcg729.spec into the source tree.
set(BCG729_DIR ${CMAKE_SOURCE_DIR}/third_party/bcg729)
if(NOT EXISTS ${BCG729_DIR}/src/encoder.c)
	message(FATAL_ERROR "bcg729 sources not found in ${BCG729_DIR}: run 'git submodule update --init'")
endif()

file(GLOB BCG729_SRCS CONFIGURE_DEPENDS ${BCG729_DIR}/src/*.c)
# src/typedef.h includes config.h, which only needs to exist
file(WRITE ${CMAKE_BINARY_DIR}/bcg729/config.h "#define BCG729_STATIC 1\n")

add_library(bcg729 STATIC ${BCG729_SRCS})
set_target_properties(bcg729 PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	C_VISIBILITY_PRESET hidden)
target_compile_definitions(bcg729 PUBLIC BCG729_STATIC PRIVATE HAVE_CONFIG_H)
target_include_directories(bcg729
	PUBLIC ${BCG729_DIR}/include
	PRIVATE ${BCG729_DIR}/src ${CMAKE_BINARY_DIR}/bcg729)
# do not re-export bcg729 API from the module
target_link_options(bcg729 INTERFACE "LINKER:--exclude-libs,libbcg729.a")

include_directories(${SEMS_INCLUDE_DIRS} ${BCG729_DIR}/include)

set(g729bcg_SRCS g729.cpp)
set(sems_module_name g729bcg)
set(sems_module_libs bcg729)
include(${SEMS_CMAKE_DIR}/module.rules.txt)
