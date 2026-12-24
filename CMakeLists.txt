cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not allowed. Create a build directory and run cmake from there.")
endif()

project(
    mad_ethbridge_fw
    VERSION 0.0.1
    DESCRIPTION "MAD Ethernet bridge firmware and simulator"
    LANGUAGES C CXX
)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

include(sanitizers)
add_sanitized_build_type()

include(FetchContent)
include(findOrFetch)
include(listSubdirectories)
include(doxyTarget)
include(findCatch2)
include(coverage)
include(fuzz)
include(benchmark)
include(styleEnforce)
include(staticAnalysis)
include(gitHooks)

# C checks types less strictly than C++, so the warnings make up for some of
# it. Applied per target, to leave fetched dependencies alone.
set(STRICT_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    -Wsign-conversion -Wcast-align -Wswitch-enum
    $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
    $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes>)

# mad_bridge is the portable C library that firmware reuses. mad_sim is the
# C++ simulator that runs it on a computer.
subdirlist(LIBS ${CMAKE_CURRENT_SOURCE_DIR}/libs)
foreach(LIB ${LIBS})
    file(GLOB_RECURSE LIB_SOURCES CONFIGURE_DEPENDS
         libs/${LIB}/src/*.c libs/${LIB}/src/*.cpp)
    add_library(${LIB} ${LIB_SOURCES})
    target_include_directories(${LIB} PUBLIC libs/${LIB}/include)
    target_include_directories(${LIB} PRIVATE libs/${LIB}/src)
    target_compile_options(${LIB} PRIVATE ${STRICT_WARNINGS})
endforeach()

# It sets the size of the structs in the public headers, so everything that
# uses the library has to be built with the same value.
set(MAD_CAPACITY 4 CACHE STRING "The largest CAPACITY a bridge can declare, 1-45")
target_compile_definitions(mad_bridge PUBLIC MAD_CAPACITY=${MAD_CAPACITY})

target_link_libraries(mad_sim PUBLIC mad_bridge)

file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS app/*.cpp)
add_executable(mad-sim-cli ${APP_SOURCES})
set_target_properties(mad-sim-cli PROPERTIES OUTPUT_NAME mad-sim)
target_link_libraries(mad-sim-cli PRIVATE ${LIBS})
target_compile_options(mad-sim-cli PRIVATE ${STRICT_WARNINGS})

enable_testing()

discover_catch2_tests(
    ROOT test
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}/Testing
    KINDS unit integration
    LINK_MATCH "^lib/([^/]+)/"
    LINK_DEFAULT ${LIBS}
    OUT_TARGETS TEST_TARGETS
)

add_fuzz_test(bridge-fuzz
    SOURCES test/lib/mad_bridge/fuzz/bridge_fuzz.c
    LIBRARIES mad_bridge
    MEMORY
)
target_compile_options(bridge-fuzz PRIVATE ${STRICT_WARNINGS})

discover_benchmarks(
    ROOT test
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}/Testing
    KINDS bench
    LINK_MATCH "^lib/([^/]+)/"
    LINK_DEFAULT ${LIBS}
    OUT_TARGETS BENCHMARK_TARGETS
)

# BENCHMARK_TARGETS are included here purely so they link successfully:
# any executable linking against a --coverage-instrumented library (every
# COV_TARGETS member is) needs that same flag itself, even though its own
# coverage is never reported (SOURCE_DIRS below has no entry under test).
add_coverage_target(
    TESTS ${TEST_TARGETS}
    TARGETS ${LIBS} mad-sim-cli ${TEST_TARGETS} ${BENCHMARK_TARGETS}
    SOURCE_DIRS libs app
    OUTPUT_DIR ${DOXYGEN_OUTPUT_DIR}/${DOXYGEN_HTML_OUTPUT}/coverage
    DEFAULT_ON_BUILD_TYPES Debug
)

# Benchmark results reach the docs through doxythings: put it on PATH or set
# DOXYTHINGS_EXECUTABLE; failing that, a pinned release is built with Go
# (see CMakeItSo's doxythings.cmake).
add_benchmark_target(
    BENCHMARKS ${BENCHMARK_TARGETS}
    OUTPUT_DIR ${CMAKE_BINARY_DIR}/Testing/benchmarks
    DOCS_DIR ${CMAKE_BINARY_DIR}/docs-generated
)

ENFORCE_STYLE(libs app test)

# check-quick is for between edits and check-full for longer intervals. Their
# settings and exceptions are in conf. The sanitized build uses Clang, so that
# the code is also tested with a second compiler.
#
# _GLIBCXX_DEBUG has the C++ standard library check how it is used. It changes
# the size of containers, so Catch2 has to be built with it too, and an
# installed one can't be used.
add_static_analysis(
    SOURCE_DIRS libs app
    FULL_SOURCE_DIRS test
    FLAWFINDER_DIRS libs/mad_bridge
    CONFIG_DIR conf
    SANITIZED_ARGS -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
                   -DBUILD_DOCUMENTATION=OFF
                   -DCMAKE_CXX_FLAGS=-D_GLIBCXX_DEBUG
                   -DCMAKE_DISABLE_FIND_PACKAGE_Catch2=ON
)

# The quick check runs before each commit and the full one before each push.
add_git_hooks()
