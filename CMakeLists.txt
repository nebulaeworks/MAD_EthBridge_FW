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
foreach(NAME base clock contract wire audio card state rules peers requests remembered_settings streams sync election coordinator controller bridge)
    file(GLOB_RECURSE ${NAME}_SOURCES CONFIGURE_DEPENDS subsystems/${NAME}/src/*.c)
    file(GLOB_RECURSE ${NAME}_HEADERS CONFIGURE_DEPENDS subsystems/${NAME}/include/*.h)
    file(GLOB_RECURSE ${NAME}_SHARED CONFIGURE_DEPENDS subsystems/${NAME}/shared/*.h)
    list(APPEND SHARED_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/subsystems/${NAME}/shared)
endforeach()

add_subsystem(base
    LIBRARY mad_bridge
    PURPOSE "Defines what every other part shares, such as IDs, moments in time and random numbers"
    SOURCES ${base_SOURCES}
    PUBLIC_HEADERS ${base_HEADERS}
    SHARED_HEADERS ${base_SHARED}
    INCLUDE_DIRS subsystems/base/include subsystems/base/shared
)

add_subsystem(clock
    LIBRARY mad_bridge
    PURPOSE "Keeps the shared time that the whole system runs on, and decides who may be its clock master"
    SOURCES ${clock_SOURCES}
    PUBLIC_HEADERS ${clock_HEADERS}
    INCLUDE_DIRS subsystems/clock/include
    DEPENDS base
)

add_subsystem(contract
    LIBRARY mad_bridge
    PURPOSE "Defines what the card contract says: registers, rates, settings and commands"
    SOURCES ${contract_SOURCES}
    PUBLIC_HEADERS ${contract_HEADERS}
    SHARED_HEADERS ${contract_SHARED}
    INCLUDE_DIRS subsystems/contract/include subsystems/contract/shared
    DEPENDS base
)

add_subsystem(wire
    LIBRARY mad_bridge
    PURPOSE "Reads and writes the messages between bridges"
    SOURCES ${wire_SOURCES}
    PUBLIC_HEADERS ${wire_HEADERS}
    SHARED_HEADERS ${wire_SHARED}
    INCLUDE_DIRS subsystems/wire/include subsystems/wire/shared
    DEPENDS base contract
)

add_subsystem(audio
    LIBRARY mad_bridge
    PURPOSE "Turns samples into frames, and frames back into samples"
    SOURCES ${audio_SOURCES}
    PUBLIC_HEADERS ${audio_HEADERS}
    SHARED_HEADERS ${audio_SHARED}
    INCLUDE_DIRS subsystems/audio/include subsystems/audio/shared
    DEPENDS base contract wire
)

add_subsystem(card
    LIBRARY mad_bridge
    PURPOSE "Sets up the bridge's own card, and follows how it is doing"
    SOURCES ${card_SOURCES}
    PUBLIC_HEADERS ${card_HEADERS}
    SHARED_HEADERS ${card_SHARED}
    INCLUDE_DIRS subsystems/card/include subsystems/card/shared
    DEPENDS base contract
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
    PRIVATE_DEPENDS base contract
)

add_subsystem(peers
    LIBRARY mad_bridge
    PURPOSE "Keeps track of the other bridges that a bridge hears"
    SOURCES ${peers_SOURCES}
    SHARED_HEADERS ${peers_SHARED}
    INCLUDE_DIRS subsystems/peers/shared
    DEPENDS base contract state wire
)

add_subsystem(requests
    LIBRARY mad_bridge
    PURPOSE "Sends commands and events to other bridges until they are answered, and answers theirs"
    SOURCES ${requests_SOURCES}
    SHARED_HEADERS ${requests_SHARED}
    INCLUDE_DIRS subsystems/requests/shared
    DEPENDS base peers wire
)

add_subsystem(remembered_settings
    LIBRARY mad_bridge
    PURPOSE "Remembers the settings of cards, to give them back after a restart"
    SOURCES ${remembered_settings_SOURCES}
    SHARED_HEADERS ${remembered_settings_SHARED}
    INCLUDE_DIRS subsystems/remembered_settings/shared
    DEPENDS base card contract peers rules state
)

add_subsystem(streams
    LIBRARY mad_bridge
    PURPOSE "Works out what the audio has to send and receive, and keeps track of how every input is doing"
    SOURCES ${streams_SOURCES}
    SHARED_HEADERS ${streams_SHARED}
    INCLUDE_DIRS subsystems/streams/shared
    DEPENDS audio base card contract remembered_settings state wire
)

add_subsystem(sync
    LIBRARY mad_bridge
    PURPOSE "Asks other bridges for the shared state and the settings of cards, and sends them to those who ask"
    SOURCES ${sync_SOURCES}
    SHARED_HEADERS ${sync_SHARED}
    INCLUDE_DIRS subsystems/sync/shared
    DEPENDS base card peers remembered_settings requests state wire
)

add_subsystem(election
    LIBRARY mad_bridge
    PURPOSE "Decides which bridge coordinates, when another takes over, and when to give way to bridges of another version"
    SOURCES ${election_SOURCES}
    SHARED_HEADERS ${election_SHARED}
    INCLUDE_DIRS subsystems/election/shared
    DEPENDS base peers state wire
)

add_subsystem(coordinator
    LIBRARY mad_bridge
    PURPOSE "Runs the system while a bridge leads it"
    SOURCES ${coordinator_SOURCES}
    SHARED_HEADERS ${coordinator_SHARED}
    INCLUDE_DIRS subsystems/coordinator/shared
    DEPENDS base card clock contract peers remembered_settings requests rules state streams wire
)

add_subsystem(controller
    LIBRARY mad_bridge
    PURPOSE "Gives a controller card what it sees of the system, such as the Host registers"
    SOURCES ${controller_SOURCES}
    SHARED_HEADERS ${controller_SHARED}
    INCLUDE_DIRS subsystems/controller/shared
    DEPENDS audio base card contract peers remembered_settings requests rules state streams wire
)

# Most of its parts belong in subsystems of their own, but they all work on the
# one mad_bridge struct, so they can't be told apart yet.
add_subsystem(bridge
    LIBRARY mad_bridge
    PURPOSE "Makes a card part of a system of bridges"
    SOURCES ${bridge_SOURCES}
    PUBLIC_HEADERS ${bridge_HEADERS} include/mad_bridge/mad_bridge.h
    DEPENDS audio base card clock contract controller coordinator election peers remembered_settings requests rules state streams sync wire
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
    ${CMAKE_CURRENT_SOURCE_DIR}/subsystems/controller/src
    ${CMAKE_CURRENT_SOURCE_DIR}/subsystems/coordinator/src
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
