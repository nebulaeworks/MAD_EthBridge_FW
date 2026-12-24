/**
 * @file
 * @test
 * How a whole system picks its sample rate, and changes it.
 */

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_rates Sample rates
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** The rates of a card that can use 48 and 96 kHz. */
constexpr std::uint16_t up_to_96 = MAD_RATE_48000 | MAD_RATE_96000;

/** The rates of a card that can use 48, 96 and 192 kHz. */
constexpr std::uint16_t up_to_192 = up_to_96 | MAD_RATE_192000;

/**
 * Puts a card into a bridge.
 *
 * @param node The bridge.
 * @param id The card's ID.
 * @param caps What it says it can do.
 * @param rates The rates it supports.
 */
void insert(Node &node, std::uint16_t id, std::uint16_t caps,
            std::uint16_t rates) {
    node.insert_card(
        {.id = id, .caps = caps, .rates = rates, .input_count = 0x0202});
}

/**
 * Whether every card could be heard if it had audio.
 *
 * @param system The bridges.
 * @return Whether that is so.
 */
bool all_heard(const System &system) {
    for (const Node *node : system.nodes) {
        if (!node->card()->is_heard()) {
            return false;
        }
    }
    return true;
}

/**
 * Whether a bridge's state says that a rate change is in progress.
 *
 * @param node The bridge.
 * @return Whether it does.
 */
bool is_changing(const Node &node) {
    return (node.state().host_status & MAD_HOST_RATE_CHANGING) != 0;
}

/**
 * The RATE register of a bridge's card.
 *
 * @param node The bridge.
 * @return Its value, in units of 100 Hz.
 */
std::uint16_t rate_of(const Node &node) {
    return node.card()->look_at(MAD_REG_RATE);
}

/**
 * A system of three bridges that starts up at 96 kHz.
 */
struct FastSystem : System {
    /** Starts it up. */
    FastSystem() : System(1, 3) {
        insert(*nodes[0], 0x0101, MAD_CAP_AUDIO_SOURCE, up_to_192);
        insert(*nodes[1], 0x0102, MAD_CAP_AUDIO_SINK, up_to_96);
        insert(*nodes[2], 0x0103, MAD_CAP_AUDIO_SINK, up_to_192);
        plug_in();
        REQUIRE(starts_up(nodes));
        REQUIRE(settles(nodes));
    }

    /**
     * Plugs in another bridge with a sink.
     *
     * @param rates The rates that the card supports.
     * @param bridge_rates The rates that the bridge supports.
     * @return The bridge.
     */
    Node &add_sink(std::uint16_t rates,
                   std::uint16_t bridge_rates = every_rate) {
        Node &added = add(99, network, {}, 4, bridge_rates);
        insert(added, 0x0200, MAD_CAP_AUDIO_SINK, rates);
        added.plug_in();
        return added;
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A system whose cards support different rates}
 * @WHEN{It starts up, and cards are added and removed}
 * @THEN{It uses the highest common rate, and only changes it if it has to}
 * @END_SCENARIO
 */
TEST_CASE("A system uses the highest common sample rate") {
    GIVEN("three cards that have 96 kHz in common") {
        FastSystem system;

        THEN("it starts at 96 kHz") {
            for (const Node *node : system.nodes) {
                REQUIRE(node->state().rate == 960);
                REQUIRE(rate_of(*node) == 960);
            }
            REQUIRE(all_heard(system));
        }

        WHEN("a card is added that can use that rate") {
            system.add_sink(up_to_192);
            bool changed = false;
            const Duration waited = system.wait_until(
                [&] {
                    changed |= is_changing(*system.nodes[0]);
                    return all_heard(system);
                },
                5s);

            THEN("nothing is interrupted") {
                REQUIRE(waited < 5s);
                REQUIRE_FALSE(changed);
                REQUIRE(rate_of(*system.nodes[3]) == 960);
            }
        }

        for (const bool is_card : {true, false}) {
            WHEN(std::string(is_card ? "a card" : "a bridge") +
                 " is added that can only use 48 kHz") {
                system.add_sink(is_card ? MAD_RATE_48000 : every_rate,
                                is_card ? every_rate : MAD_RATE_48000);
                REQUIRE(system.wait_until(
                            [&] { return is_changing(*system.nodes[0]); }, 5s) <
                        5s);
                bool is_too_early = false;
                const Duration waited = system.wait_until(
                    [&] {
                        is_too_early |= is_changing(*system.nodes[0]) &&
                                        system.nodes[0]->card()->is_heard() &&
                                        rate_of(*system.nodes[0]) == 480;
                        return all_heard(system);
                    },
                    2s);

                THEN("the whole system changes to 48 kHz, in under half a "
                     "second") {
                    REQUIRE(waited < 500ms);
                    REQUIRE_FALSE(is_too_early);
                    for (const Node *node : system.nodes) {
                        REQUIRE(node->state().rate == 480);
                        REQUIRE(rate_of(*node) == 480);
                        REQUIRE_FALSE(is_changing(*node));
                    }
                    REQUIRE(system.nodes[3]->state().routes[0].delay == 19);
                }

                THEN("it stays there once that card is gone") {
                    system.nodes[3]->unplug();
                    system.simulation.run_for(5s);
                    REQUIRE(system.nodes[0]->state().rate == 480);
                    REQUIRE(system.nodes[0]->card()->is_heard());
                }
            }
        }

        WHEN("a card without audio is added") {
            Node &added = system.add(99, system.network);
            insert(added, 0x0200, 0, 0);
            added.plug_in();
            system.simulation.run_for(5s);

            THEN("it does not limit the rate") {
                REQUIRE(system.nodes[0]->state().rate == 960);
                REQUIRE(added.card()->is_heard());
            }
        }

        WHEN("a card that returns can still only use 96 kHz") {
            system.nodes[1]->unplug();
            system.simulation.run_for(5s);

            THEN("the rate is the same all the time") {
                REQUIRE(system.nodes[0]->state().rate == 960);
                system.nodes[1]->plug_in();
                REQUIRE(system.settles(system.nodes));
                REQUIRE(system.nodes[0]->state().rate == 960);
                REQUIRE(all_heard(system));
            }
        }
    }

    GIVEN("a second mixer that can only use 48 kHz") {
        constexpr std::uint16_t mixer =
            MAD_CAP_MIXER | MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;
        System system(1, 3);
        insert(*system.nodes[0], 0x0101, mixer, up_to_96);
        insert(*system.nodes[1], 0x0102, mixer, MAD_RATE_48000);
        insert(*system.nodes[2], 0x0103, MAD_CAP_AUDIO_SINK, up_to_96);
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));

        THEN("it does not limit the rate either, because it is disabled") {
            REQUIRE(system.nodes[0]->state().rate == 960);
            REQUIRE(rate_of(*system.nodes[1]) == 0);
            REQUIRE_FALSE(system.nodes[1]->card()->is_heard());
            REQUIRE(system.nodes[2]->card()->is_heard());
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system whose sample rate is changing}
 * @WHEN{A card does not lock to its clocks, or the coordinator is lost}
 * @THEN{The other cards are heard again all the same}
 * @END_SCENARIO
 */
TEST_CASE("A change of sample rate always ends") {
    GIVEN("a system that changes from 96 to 48 kHz") {
        FastSystem system;
        Node &observer = *system.nodes[1];
        const auto change = [&] {
            system.add_sink(MAD_RATE_48000);
            REQUIRE(system.wait_until([&] { return is_changing(observer); },
                                      5s) < 5s);
        };

        WHEN("nothing goes wrong") {
            change();
            constexpr Duration never = Duration::max();
            std::vector<Duration> heard(3, never);
            Duration waited{};
            while (waited < 1s) {
                system.simulation.run_for(1ms);
                waited += 1ms;
                for (std::size_t i = 0; i < heard.size(); ++i) {
                    if (heard[i] == never && rate_of(*system.nodes[i]) == 480 &&
                        system.nodes[i]->card()->is_heard()) {
                        heard[i] = waited;
                    }
                }
            }

            THEN("all cards are heard again at the same time") {
                REQUIRE(heard[0] != never);
                for (const Duration moment : heard) {
                    REQUIRE(moment >= heard[0] - 2ms);
                    REQUIRE(moment <= heard[0] + 2ms);
                }
            }
        }

        WHEN("one card takes far too long to lock") {
            system.nodes[2]->insert_card({.id = 0x0103,
                                          .rates = up_to_192,
                                          .input_count = 0x0202,
                                          .lock_time = 3s});
            system.simulation.run_for(8s);
            REQUIRE(system.settles(system.nodes));
            REQUIRE(all_heard(system));
            change();

            THEN("the others don't wait for it longer than 500 ms") {
                const Duration waited = system.wait_until(
                    [&] {
                        return rate_of(observer) == 480 &&
                               observer.card()->is_heard();
                    },
                    2s);
                REQUIRE(waited > 500ms);
                REQUIRE(waited < 800ms);
                REQUIRE_FALSE(system.nodes[2]->card()->is_heard());
                system.simulation.run_for(5s);
                REQUIRE(system.nodes[2]->card()->is_heard());
            }
        }

        WHEN("the coordinator is lost meanwhile") {
            change();
            Node *coordinator = agreed_coordinator(system.nodes);
            REQUIRE(coordinator != nullptr);
            REQUIRE(coordinator != &observer);
            coordinator->power_off();

            THEN("another bridge finishes the change") {
                const Duration waited = system.wait_until(
                    [&] {
                        return !is_changing(observer) &&
                               observer.card()->is_heard();
                    },
                    5s);
                REQUIRE(waited < 3s);
                REQUIRE(rate_of(observer) == 480);
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
