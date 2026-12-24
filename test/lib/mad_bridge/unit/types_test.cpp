/**
 * @file
 * @test
 * The value types and the random source.
 */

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
