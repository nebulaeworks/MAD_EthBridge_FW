/**
 * @file
 * @test
 * The value types, sample rates and the random source.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_types Value types
 * @ingroup mad_bridge_test_unit
 * @{
 */

/**
 * @START_SCENARIO
 * @GIVEN{Bridge IDs that differ in their first and last bytes}
 * @WHEN{They are compared}
 * @THEN{The first byte counts most}
 * @END_SCENARIO
 */
TEST_CASE("Bridge IDs are ordered from their first byte") {
    GIVEN("bridge IDs that differ in their first and last bytes") {
        const mad_bridge_id low{{0x02, 0, 0, 0, 0, 0xFF}};
        const mad_bridge_id high{{0xFE, 0, 0, 0, 0, 0x01}};

        WHEN("they are compared") {
            THEN("the first byte counts most") {
                REQUIRE(mad_bridge_id_compare(low, high) < 0);
                REQUIRE(mad_bridge_id_compare(high, low) > 0);
                REQUIRE(mad_bridge_id_compare(low, low) == 0);
                REQUIRE(mad_bridge_id_is_none({}));
                REQUIRE_FALSE(mad_bridge_id_is_none(low));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Sets of sample rates from both families}
 * @WHEN{They are asked for a rate, or for the highest one}
 * @THEN{The order of the bits does not matter, and unknown rates are in none
 * of them}
 * @END_SCENARIO
 */
TEST_CASE("Sets of sample rates know what is in them") {
    GIVEN("sets of sample rates from both families") {
        constexpr std::uint16_t low = MAD_RATE_44100 | MAD_RATE_48000;
        constexpr std::uint16_t high = MAD_RATE_352800 | MAD_RATE_96000;

        WHEN("they are asked for a rate") {
            THEN("only those in the set are found") {
                REQUIRE(mad_rates_include(low, 441));
                REQUIRE(mad_rates_include(low, 480));
                REQUIRE_FALSE(mad_rates_include(low, 960));
                REQUIRE_FALSE(mad_rates_include(0xFFFF, 0));
                REQUIRE_FALSE(mad_rates_include(0xFFFF, 500));
            }
        }

        WHEN("they are asked for the highest one") {
            THEN("it is the highest in Hz, not the highest bit") {
                REQUIRE(mad_rates_highest(low) == 480);
                REQUIRE(mad_rates_highest(high) == 3528);
                REQUIRE(mad_rates_highest(0) == 0);
                REQUIRE(mad_rates_highest(0xFF00) == 0);
            }
        }

        WHEN("a rate is compared with the base rate of its family") {
            THEN("it is 1, 2, 4 or 8 times as high") {
                REQUIRE(mad_rate_multiple(441) == 1);
                REQUIRE(mad_rate_multiple(882) == 2);
                REQUIRE(mad_rate_multiple(1920) == 4);
                REQUIRE(mad_rate_multiple(3840) == 8);
                REQUIRE(mad_rate_multiple(500) == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{An instant that never comes}
 * @WHEN{It is checked at the last possible time}
 * @THEN{It still has not come}
 * @END_SCENARIO
 */
TEST_CASE("MAD_NEVER is never reached") {
    GIVEN("an instant that never comes") {
        const mad_instant never{MAD_NEVER};

        WHEN("it is checked at the last possible time") {
            THEN("it still has not come") {
                REQUIRE_FALSE(mad_instant_reached(never, never));
                REQUIRE(mad_instant_reached({5}, {5}));
                REQUIRE_FALSE(mad_instant_reached({6}, {5}));
                REQUIRE(mad_instant_earlier(never, {5}).ns == 5);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A seed whose SplitMix64 sequence is published}
 * @WHEN{Numbers are drawn}
 * @THEN{They match the published ones}
 * @END_SCENARIO
 */
TEST_CASE("The random source matches published SplitMix64 values") {
    GIVEN("a seed whose SplitMix64 sequence is published") {
        mad_random random{1234567};

        WHEN("numbers are drawn") {
            THEN("they match the published ones") {
                REQUIRE(mad_random_next(&random) == 6457827717110365317ULL);
                REQUIRE(mad_random_next(&random) == 3203168211198807973ULL);
                REQUIRE(mad_random_next(&random) == 9817491932198370423ULL);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
