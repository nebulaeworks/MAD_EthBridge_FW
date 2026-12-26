/**
 * @file
 * @test
 * Two bridges on one switch: whether they hear each other, and learn about
 * each other's cards.
 */

#include <chrono>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_two_bridges Two bridges
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/**
 * Two bridges on one switch, each with a card, their cables unplugged.
 */
struct Pair {
    /** The simulated system. */
    Simulation simulation;

    /** The bridge with the lower ID. */
    Node &first;

    /** The other bridge. */
    Node &second;

    /**
     * Adds the bridges and their cards.
     *
     * @param seed Decides everything that is left to chance.
     * @param link How both cables behave.
     */
    explicit Pair(std::uint64_t seed, LinkConfig link = {})
        : simulation(seed), first(simulation.add_bridge(
                                {.id = numbered_bridge_id(1), .link = link})),
          second(simulation.add_bridge(
              {.id = numbered_bridge_id(2), .link = link})) {
        first.insert_card({.id = 0x0101, .caps = MAD_CAP_AUDIO_SOURCE});
        second.insert_card({.id = 0x0202});
    }

    /** Plugs in both cables. */
    void plug_in() {
        first.plug_in();
        second.plug_in();
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Two bridges with a card each}
 * @WHEN{Their cables are plugged in}
 * @THEN{They hear each other within 11 ms, and know each other's cards
 * once those have started}
 * @END_SCENARIO
 */
TEST_CASE("Two bridges hear each other and learn about their cards") {
    GIVEN("two bridges with a card each") {
        Pair pair(1);
        pair.simulation.run_for(1s);
        REQUIRE_FALSE(pair.first.hears(pair.second));

        WHEN("their cables are plugged in") {
            pair.plug_in();
            pair.simulation.run_for(11ms);

            THEN("they hear each other and know each other's cards") {
                REQUIRE(pair.first.hears(pair.second));
                REQUIRE(pair.second.hears(pair.first));
                const auto *message = pair.first.heard_from(pair.second);
                REQUIRE(message->card.id == 0x0202);
                REQUIRE(message->status == MAD_STATUS_READY);
                REQUIRE(message->abilities.inputs == 2);
                REQUIRE(pair.second.heard_from(pair.first)->card.id == 0x0101);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Two bridges that hear each other}
 * @WHEN{One is unplugged and later plugged back in}
 * @THEN{Each notices within 3 s, and hears the other again within 1 s}
 * @END_SCENARIO
 */
TEST_CASE("Two bridges notice when one is unplugged and comes back") {
    GIVEN("two bridges that hear each other") {
        Pair pair(2);
        pair.plug_in();
        pair.simulation.run_for(2s);
        REQUIRE(pair.first.hears(pair.second));

        WHEN("one is unplugged") {
            pair.second.unplug();
            pair.simulation.run_for(1900ms);
            REQUIRE(pair.first.hears(pair.second));
            pair.simulation.run_for(1100ms);

            THEN("each notices, and hears the other again when it returns") {
                REQUIRE_FALSE(pair.first.hears(pair.second));
                REQUIRE_FALSE(pair.second.hears(pair.first));
                pair.second.plug_in();
                pair.simulation.run_for(11ms);
                REQUIRE(pair.first.hears(pair.second));
                pair.simulation.run_for(1s);
                REQUIRE(pair.second.hears(pair.first));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Two bridges that know each other's cards}
 * @WHEN{Something happens to one card}
 * @THEN{The other bridge hears about it}
 * @END_SCENARIO
 */
TEST_CASE("A bridge hears about changes to the other card") {
    GIVEN("two bridges that know each other's cards") {
        Pair pair(3);
        pair.plug_in();
        // The clocks have to synchronise first, or no card can lock to them.
        pair.simulation.run_for(8s);
        const auto *message = pair.first.heard_from(pair.second);
        const unsigned restarts = message->restarts;

        WHEN("the card is removed") {
            pair.second.remove_card();
            pair.simulation.run_for(11ms);

            THEN("the other bridge knows at once") {
                REQUIRE_FALSE(message->sender.has_card);
                REQUIRE(message->card.id == 0);
            }
        }

        WHEN("the card breaks down") {
            pair.second.card()->break_down();
            pair.simulation.run_for(2s);

            THEN("fault 1 is reported within 2 s") {
                REQUIRE(message->faults == 1 << MAD_FAULT_NO_ANSWER);
                REQUIRE(message->status == 0);
            }
        }

        WHEN("the card hangs") {
            pair.second.card()->hang();
            bool reported = false;
            for (int i = 0; i < 200; ++i) {
                pair.simulation.run_for(10ms);
                reported |= message->faults == 1 << MAD_FAULT_NO_ANSWER;
            }

            THEN("fault 1 is reported, and a reset brings the card back") {
                REQUIRE(reported);
                REQUIRE(message->faults == 0);
                REQUIRE(message->status ==
                        (MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK));
                REQUIRE(message->restarts != restarts);
            }
        }

        WHEN("the card restarts by itself") {
            pair.second.card()->restart();
            pair.simulation.run_for(2s);

            THEN("it is READY again, with a new restart count") {
                REQUIRE(message->faults == 0);
                REQUIRE(message->status ==
                        (MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK));
                REQUIRE(message->restarts != restarts);
            }
        }

        WHEN("a card that is slow to start takes its place") {
            pair.second.insert_card({.id = 0x0303, .ready_time = 8s});
            pair.simulation.run_for(6s);

            THEN("fault 2 is reported, and cleared once it is READY") {
                REQUIRE(message->card.id == 0x0303);
                REQUIRE(message->faults == 1 << MAD_FAULT_NOT_READY);
                pair.simulation.run_for(3s);
                REQUIRE(message->faults == 0);
                REQUIRE(message->status ==
                        (MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system with lossy cables and events that depend on chance}
 * @WHEN{It is run twice with one seed, and once with another}
 * @THEN{The first two runs match exactly and the third does not}
 * @END_SCENARIO
 */
TEST_CASE("A seed repeats a run exactly") {
    GIVEN("a system with lossy cables and events that depend on chance") {
        const auto history = [](std::uint64_t seed) {
            Pair pair(seed, {.lost_per_million = 300'000});
            pair.plug_in();
            std::vector<std::uint64_t> seen;
            for (int step = 0; step < 6000; ++step) {
                pair.simulation.run_for(10ms);
                const SwitchCounters &counters = pair.simulation.counters();
                seen.push_back(counters.delivered);
                seen.push_back(counters.lost);
                seen.push_back(pair.first.hears(pair.second) ? 1 : 0);
            }
            return seen;
        };

        WHEN("it is run twice with one seed, and once with another") {
            const auto run = history(7);

            THEN("the first two runs match exactly and the third does not") {
                REQUIRE(run == history(7));
                REQUIRE(run != history(8));
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
