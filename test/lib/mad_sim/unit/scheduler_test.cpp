/**
 * @file
 * @test
 * The order in which Scheduler runs events.
 */

#include <chrono>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

using namespace std::chrono_literals;

namespace mad::sim::test::unit {

/**
 * @defgroup mad_sim_test_unit_scheduler Scheduler
 * @ingroup mad_sim_test_unit
 * @{
 */

/**
 * @START_SCENARIO
 * @GIVEN{Events scheduled out of order, two of them for the same time}
 * @WHEN{Time passes}
 * @THEN{They run by time, then in the order they were scheduled}
 * @END_SCENARIO
 */
TEST_CASE("Scheduler runs events by time and then by order added") {
    GIVEN("events scheduled out of order, two of them for the same time") {
        Scheduler scheduler;
        std::vector<int> order;
        scheduler.after(3ms, [&] { order.push_back(4); });
        scheduler.after(1ms, [&] {
            order.push_back(1);
            scheduler.after(1ms, [&] { order.push_back(3); });
        });
        scheduler.after(2ms, [&] { order.push_back(2); });

        WHEN("time passes") {
            scheduler.run_for(2ms);

            THEN("they run by time, then in the order they were scheduled") {
                REQUIRE(order == std::vector{1, 2, 3});
                REQUIRE(scheduler.now() == Time{2ms});
                REQUIRE(scheduler.pending() == 1);
                scheduler.run_for(5ms);
                REQUIRE(order == std::vector{1, 2, 3, 4});
                REQUIRE(scheduler.now() == Time{7ms});
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::unit
