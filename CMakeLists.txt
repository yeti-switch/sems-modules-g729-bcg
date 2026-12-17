cmake_minimum_required(VERSION 3.22)
project(g729-bcg C CXX)

# as sems itself: its headers (log.h) need C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(G729BCG_BUILD_TESTS "Build bcg729 conformance tests and benchmark" OFF)

if(NOT SEMS_CMAKE_DIR)
	set(SEMS_CMAKE_DIR /usr/share/cmake/sems)
endif()
list(APPEND CMAKE_MODULE_PATH ${SEMS_CMAKE_DIR})
find_package(SEMS REQUIRED)

# bcg729 from third_party/bcg729 (git subtree), built once per x86-64 level
# and linked statically; the module picks a variant at load time.
include(${CMAKE_SOURCE_DIR}/cmake/bcg729.cmake)

include_directories(${SEMS_INCLUDE_DIRS} ${CMAKE_SOURCE_DIR} ${BCG729_DIR}/include)
add_definitions(-DBCG729_STATIC)

set(g729bcg_SRCS g729.cpp)
set(sems_module_name g729bcg)
set(sems_module_libs bcg729_dispatch)
include(${SEMS_CMAKE_DIR}/module.rules.txt)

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
