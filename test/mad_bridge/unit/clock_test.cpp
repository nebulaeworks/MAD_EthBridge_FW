/**
 * @file
 * @test
 * When a bridge counts as synchronised, and when it may be clock master.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_clock Clock
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** One second, in nanoseconds. */
constexpr std::uint64_t second = 1'000'000'000;

/** A tenth of a second, in nanoseconds. */
constexpr std::uint64_t tenth = second / 10;

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is not synchronised}
 * @WHEN{It hears others, or does not}
 * @THEN{It may be clock master only once it has heard no synchronised one
 * for 3 s}
 * @END_SCENARIO
 */
TEST_CASE("A bridge waits before it acts as clock master") {
    GIVEN("a bridge that is not synchronised") {
        mad_clock clock{};

        WHEN("it hears no other bridge") {
            THEN("it may never be clock master") {
                REQUIRE_FALSE(mad_clock_may_be_master(&clock, {60 * second}));
            }
        }

        WHEN("it hears one that is not synchronised either") {
            for (std::uint64_t t = 0; t <= 30; ++t) {
                mad_clock_hear(&clock, {second + t * tenth}, false);
            }

            THEN("it may be clock master 3 s after it first heard it") {
                REQUIRE_FALSE(
                    mad_clock_may_be_master(&clock, {4 * second - 1}));
                REQUIRE(mad_clock_may_be_master(&clock, {4 * second}));
            }
        }

        WHEN("it then hears a synchronised one") {
            mad_clock_hear(&clock, {second}, false);
            mad_clock_hear(&clock, {2 * second}, true);

            THEN("the 3 s start again") {
                REQUIRE_FALSE(mad_clock_may_be_master(&clock, {4 * second}));
                REQUIRE(mad_clock_may_be_master(&clock, {5 * second}));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is synchronised}
 * @WHEN{It loses its clock master, every other bridge, or its link}
 * @THEN{It stays synchronised only in the first case}
 * @END_SCENARIO
 */
TEST_CASE("A bridge stops being synchronised when it is alone") {
    GIVEN("a bridge that is synchronised") {
        mad_clock clock{};
        mad_clock_set(&clock, {second}, {500}, true);
        REQUIRE_FALSE(clock.synchronised);
        mad_clock_hear(&clock, {second}, true);
        mad_clock_set(&clock, {second}, {500}, true);
        REQUIRE(clock.synchronised);
        REQUIRE(mad_clock_shared(&clock, {second + 7}).ns == 507);

        WHEN("it loses its clock master but hears another bridge") {
            mad_clock_set(&clock, {second}, {500}, false);
            mad_clock_hear(&clock, {second + 9 * tenth}, false);
            mad_clock_poll(&clock, {2 * second});

            THEN("it is still synchronised and may take over") {
                REQUIRE(clock.synchronised);
                REQUIRE(mad_clock_may_be_master(&clock, {2 * second}));
            }
        }

        WHEN("it hears no other bridge for 1 s") {
            REQUIRE(mad_clock_next_poll(&clock).ns == 2 * second);
            mad_clock_poll(&clock, {2 * second - 1});
            REQUIRE(clock.synchronised);
            mad_clock_poll(&clock, {2 * second});

            THEN("it is not synchronised, but keeps its time") {
                REQUIRE_FALSE(clock.synchronised);
                REQUIRE(mad_clock_next_poll(&clock).ns == MAD_NEVER);
                REQUIRE(mad_clock_shared(&clock, {second + 7}).ns == 507);
            }
        }

        WHEN("its link goes down") {
            mad_clock_lose_link(&clock);

            THEN("it is not synchronised") {
                REQUIRE_FALSE(clock.synchronised);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows shared time}
 * @WHEN{That time moves on in step with its own, drifts, or jumps}
 * @THEN{Only a jump is too much for the audio clocks to follow}
 * @END_SCENARIO
 */
TEST_CASE("A jump in shared time is noticed") {
    GIVEN("a bridge that follows shared time") {
        constexpr std::uint64_t limit = 100'000;
        mad_clock clock{};
        mad_clock_set(&clock, {second}, {5 * second}, true);

        THEN("a small difference is no jump, in either direction") {
            REQUIRE_FALSE(
                mad_clock_set(&clock, {2 * second}, {6 * second}, true));
            REQUIRE_FALSE(mad_clock_set(&clock, {2 * second},
                                        {6 * second + limit}, true));
            REQUIRE_FALSE(
                mad_clock_set(&clock, {2 * second}, {6 * second}, true));
        }

        THEN("a large one is, in either direction") {
            REQUIRE(mad_clock_set(&clock, {second}, {5 * second + limit + 1},
                                  true));
            REQUIRE(mad_clock_set(&clock, {second}, {5 * second}, true));
            REQUIRE(mad_clock_set(&clock, {second}, {0}, true));
            REQUIRE_FALSE(mad_clock_set(&clock, {second}, {0}, true));
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
