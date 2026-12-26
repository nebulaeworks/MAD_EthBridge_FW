cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not allowed. Create a build directory and run cmake from there.")
endif()

project(
    mad_ethbridge_fw
    VERSION 0.0.1
    DESCRIPTION "The logic of a MAD Ethernet bridge, as a portable C library"
    LANGUAGES C
)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# How this repository is built on its own.
if(PROJECT_IS_TOP_LEVEL)
    enable_language(CXX)
    set(CMAKE_CXX_STANDARD 26)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Debug)
    endif()

    include(sanitizers)
    add_sanitized_build_type()
endif()

# C checks types less strictly than C++, so the warnings make up for some of
# it. Applied per target, to leave fetched dependencies alone.
set(STRICT_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    -Wsign-conversion -Wcast-align -Wswitch-enum
    $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
    $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes>)

include(architecture)
include(architecture_policies.cmake)

# The subsystems that mad_bridge is made of, from the lowest up. Each only uses
# those above it in this list, and the build checks that.
#
# Each has a directory of its own in subsystems. Its include is for whoever
# uses the library, shared is for the other subsystems, and src is private. New
# files there are found by themselves.
foreach(NAME base wire audio card state rules writes commands peers memory choice sync follower places rate changes setup bridge)
    file(GLOB_RECURSE ${NAME}_SOURCES CONFIGURE_DEPENDS subsystems/${NAME}/src/*.c)
    file(GLOB_RECURSE ${NAME}_HEADERS CONFIGURE_DEPENDS subsystems/${NAME}/include/*.h)
    file(GLOB_RECURSE ${NAME}_SHARED CONFIGURE_DEPENDS subsystems/${NAME}/shared/*.h)
    list(APPEND SHARED_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/subsystems/${NAME}/shared)
endforeach()

add_subsystem(base
    LIBRARY mad_bridge
    PURPOSE "Defines what every other part shares, such as IDs, times and registers"
    SOURCES ${base_SOURCES}
    PUBLIC_HEADERS ${base_HEADERS}
    SHARED_HEADERS ${base_SHARED}
    INCLUDE_DIRS subsystems/base/include subsystems/base/shared
)

add_subsystem(wire
    LIBRARY mad_bridge
    PURPOSE "Reads and writes the messages between bridges"
    SOURCES ${wire_SOURCES}
    PUBLIC_HEADERS ${wire_HEADERS}
    SHARED_HEADERS ${wire_SHARED}
    INCLUDE_DIRS subsystems/wire/include subsystems/wire/shared
    DEPENDS base
)

add_subsystem(audio
    LIBRARY mad_bridge
    PURPOSE "Turns samples into frames, and frames back into samples"
    SOURCES ${audio_SOURCES}
    PUBLIC_HEADERS ${audio_HEADERS}
    SHARED_HEADERS ${audio_SHARED}
    INCLUDE_DIRS subsystems/audio/include subsystems/audio/shared
    DEPENDS base wire
)

add_subsystem(card
    LIBRARY mad_bridge
    PURPOSE "Sets up the bridge's own card, and follows how it is doing"
    SOURCES ${card_SOURCES}
    PUBLIC_HEADERS ${card_HEADERS}
    SHARED_HEADERS ${card_SHARED}
    INCLUDE_DIRS subsystems/card/include subsystems/card/shared
    DEPENDS audio base wire
)

add_subsystem(state
    LIBRARY mad_bridge
    PURPOSE "Holds the shared state"
    SOURCES ${state_SOURCES}
    SHARED_HEADERS ${state_SHARED}
    INCLUDE_DIRS subsystems/state/shared
    DEPENDS base wire
)

add_subsystem(rules
    LIBRARY mad_bridge
    PURPOSE "Works out the default setup, and what each route needs"
    SOURCES ${rules_SOURCES}
    SHARED_HEADERS ${rules_SHARED}
    INCLUDE_DIRS subsystems/rules/shared
    DEPENDS state
    PRIVATE_DEPENDS base
)

add_subsystem(writes
    LIBRARY mad_bridge
    PURPOSE "Knows what commands write to cards, and holds those that wait"
    SOURCES ${writes_SOURCES}
    SHARED_HEADERS ${writes_SHARED}
    INCLUDE_DIRS subsystems/writes/shared
    DEPENDS base wire
)

add_subsystem(commands
    LIBRARY mad_bridge
    PURPOSE "Sends commands to other bridges, and answers theirs"
    SOURCES ${commands_SOURCES}
    SHARED_HEADERS ${commands_SHARED}
    INCLUDE_DIRS subsystems/commands/shared
    DEPENDS base card wire
)

add_subsystem(peers
    LIBRARY mad_bridge
    PURPOSE "Keeps track of the other bridges that a bridge hears"
    SOURCES ${peers_SOURCES}
    SHARED_HEADERS ${peers_SHARED}
    INCLUDE_DIRS subsystems/peers/shared
    DEPENDS base state wire
)

add_subsystem(memory
    LIBRARY mad_bridge
    PURPOSE "Remembers the settings of cards, to give them back after a restart"
    SOURCES ${memory_SOURCES}
    SHARED_HEADERS ${memory_SHARED}
    INCLUDE_DIRS subsystems/memory/shared
    DEPENDS base card peers rules state wire
)

add_subsystem(choice
    LIBRARY mad_bridge
    PURPOSE "Decides which state a bridge holds, and when to fetch another"
    SOURCES ${choice_SOURCES}
    SHARED_HEADERS ${choice_SHARED}
    INCLUDE_DIRS subsystems/choice/shared
    DEPENDS base peers state
)

add_subsystem(sync
    LIBRARY mad_bridge
    PURPOSE "Asks other bridges for the shared state, and sends it to those who ask"
    SOURCES ${sync_SOURCES}
    SHARED_HEADERS ${sync_SHARED}
    INCLUDE_DIRS subsystems/sync/shared
    DEPENDS base card choice commands memory peers state wire
)

add_subsystem(follower
    LIBRARY mad_bridge
    PURPOSE "Decides which coordinator a bridge follows, and when it takes over"
    SOURCES ${follower_SOURCES}
    SHARED_HEADERS ${follower_SHARED}
    INCLUDE_DIRS subsystems/follower/shared
    DEPENDS base peers state wire
)

add_subsystem(places
    LIBRARY mad_bridge
    PURPOSE "Decides which bridges and cards have room in the system"
    SOURCES ${places_SOURCES}
    SHARED_HEADERS ${places_SHARED}
    INCLUDE_DIRS subsystems/places/shared
    DEPENDS base peers state wire
)

add_subsystem(rate
    LIBRARY mad_bridge
    PURPOSE "Picks the sample rate that the cards of the system can share"
    SOURCES ${rate_SOURCES}
    SHARED_HEADERS ${rate_SHARED}
    INCLUDE_DIRS subsystems/rate/shared
    DEPENDS base memory peers rules state wire writes
)

add_subsystem(changes
    LIBRARY mad_bridge
    PURPOSE "Decides whether a write to a card or the host is accepted, and makes the changes it asks for"
    SOURCES ${changes_SOURCES}
    SHARED_HEADERS ${changes_SHARED}
    INCLUDE_DIRS subsystems/changes/shared
    DEPENDS base rules state wire writes
)

add_subsystem(setup
    LIBRARY mad_bridge
    PURPOSE "Gives the cards the settings that they should have"
    SOURCES ${setup_SOURCES}
    SHARED_HEADERS ${setup_SHARED}
    INCLUDE_DIRS subsystems/setup/shared
    DEPENDS base card commands memory peers rules state wire writes
)

# Most of its parts belong in subsystems of their own, but they all work on the
# one mad_bridge struct, so they can't be told apart yet.
add_subsystem(bridge
    LIBRARY mad_bridge
    PURPOSE "Makes a card part of a system of bridges"
    SOURCES ${bridge_SOURCES}
    PUBLIC_HEADERS ${bridge_HEADERS} include/mad_bridge/mad_bridge.h
    DEPENDS audio base card changes choice commands follower memory peers places rate rules setup state sync wire writes
)

target_compile_options(mad_bridge PRIVATE ${STRICT_WARNINGS})

# It sets how much memory a bridge needs, and is private to the library.
set(MAD_CAPACITY 4 CACHE STRING "The largest CAPACITY a bridge can declare, 1-45")
target_compile_definitions(mad_bridge PRIVATE MAD_CAPACITY=${MAD_CAPACITY})

# Projects that use the library don't need the rest: the simulator, the tests
# and the tools.
if(NOT PROJECT_IS_TOP_LEVEL)
    return()
endif()

# The simulator and the tests look inside the library, so they need it too.
add_compile_definitions(MAD_CAPACITY=${MAD_CAPACITY})

include(FetchContent)
include(findOrFetch)
include(doxyTarget)
include(findCatch2)
include(coverage)
include(fuzz)
include(benchmark)
include(styleEnforce)
include(staticAnalysis)
include(gitHooks)

# mad_sim is the C++ simulator, which runs the library on a computer.
file(GLOB_RECURSE SIM_SOURCES CONFIGURE_DEPENDS test/mad_sim/src/*.cpp)
add_library(mad_sim ${SIM_SOURCES})
# The simulator and the tests look inside the library: at the headers that are
# shared between its subsystems, and at those of the bridge. The test directory
# is there for what they share.
set(INSIDE_DIRS ${SHARED_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/subsystems/bridge/src
    ${CMAKE_CURRENT_SOURCE_DIR}/test)
target_include_directories(mad_sim PUBLIC test/mad_sim/include ${INSIDE_DIRS})
target_include_directories(mad_sim PRIVATE test/mad_sim/src)
target_link_libraries(mad_sim PUBLIC mad_bridge)
target_compile_options(mad_sim PRIVATE ${STRICT_WARNINGS})

file(GLOB EXAMPLE_SOURCES CONFIGURE_DEPENDS examples/*.cpp)
foreach(SOURCE ${EXAMPLE_SOURCES})
    get_filename_component(EXAMPLE ${SOURCE} NAME_WE)
    add_executable(${EXAMPLE} ${SOURCE})
    target_link_libraries(${EXAMPLE} PRIVATE mad_sim)
    target_compile_options(${EXAMPLE} PRIVATE ${STRICT_WARNINGS})
    list(APPEND EXAMPLES ${EXAMPLE})
endforeach()

enable_testing()

discover_catch2_tests(
    ROOT test
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}/Testing
    KINDS unit integration
    LINK_MATCH "^([^/]+)/"
    OUT_TARGETS TEST_TARGETS
)

# The tests of the library itself look inside the bridge, which is private.
target_include_directories(mad_bridge_unit PRIVATE ${INSIDE_DIRS})

# The fuzz test also looks inside the library. The memory variant compiles the
# library itself, so it takes the directories from the bridge subsystem.
target_include_directories(bridge PRIVATE ${INSIDE_DIRS})
add_fuzz_test(bridge-fuzz
    SOURCES test/mad_bridge/fuzz/bridge_fuzz.c
    LIBRARIES mad_bridge
    MEMORY
)
target_compile_options(bridge-fuzz PRIVATE ${STRICT_WARNINGS})
target_include_directories(bridge-fuzz PRIVATE ${INSIDE_DIRS})
if(TARGET bridge-fuzz-address)
    target_include_directories(bridge-fuzz-address PRIVATE ${INSIDE_DIRS})
endif()

discover_benchmarks(
    ROOT test
    OUTPUT_ROOT ${CMAKE_BINARY_DIR}/Testing
    KINDS bench
    LINK_MATCH "^([^/]+)/"
    OUT_TARGETS BENCHMARK_TARGETS
)

# BENCHMARK_TARGETS are included here purely so they link successfully:
# any executable linking against a --coverage-instrumented library (every
# COV_TARGETS member is) needs that same flag itself, even though its own
# coverage is never reported (SOURCE_DIRS below has no entry under test).
add_coverage_target(
    TESTS ${TEST_TARGETS}
    TARGETS mad_bridge mad_sim ${EXAMPLES} ${TEST_TARGETS} ${BENCHMARK_TARGETS}
    SOURCE_DIRS include subsystems examples test/mad_sim/include test/mad_sim/src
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

ENFORCE_STYLE(include subsystems examples test)

# check-quick is for between edits and check-full for longer intervals. Their
# settings and exceptions are in conf. The sanitized build uses Clang, so that
# the code is also tested with a second compiler.
#
# _GLIBCXX_DEBUG has the C++ standard library check how it is used. It changes
# the size of containers, so Catch2 has to be built with it too, and an
# installed one can't be used.
add_static_analysis(
    SOURCE_DIRS include subsystems examples test/mad_sim/include test/mad_sim/src
    FULL_SOURCE_DIRS test
    FLAWFINDER_DIRS include subsystems
    CONFIG_DIR conf
    SANITIZED_ARGS -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
                   -DBUILD_DOCUMENTATION=OFF
                   -DCMAKE_CXX_FLAGS=-D_GLIBCXX_DEBUG
                   -DCMAKE_DISABLE_FIND_PACKAGE_Catch2=ON
)

# The quick check runs before each commit and the full one before each push.
add_git_hooks()
