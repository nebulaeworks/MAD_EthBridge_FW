/**
 * @file
 * @test
 * Whole systems that have no controller, so that the default setup decides
 * what plays where. The key tests that are mentioned are those in section 11 of
 * the transport specification.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "bridge_struct.h"
#include "mad_sim/mad_sim.h"

#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_default_setup Default setup
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** What a source says it can do. */
constexpr std::uint16_t source_caps = MAD_CAP_AUDIO_SOURCE;

/** What a sink says it can do. */
constexpr std::uint16_t sink_caps = MAD_CAP_AUDIO_SINK;

/** What a mixer says it can do. */
constexpr std::uint16_t mixer_caps =
    MAD_CAP_MIXER | MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;

/**
 * Puts a card with two inputs into each bridge, in order.
 *
 * @param system The bridges, which have not been plugged in.
 * @param caps What each card says it can do.
 */
void insert_cards(System &system, const std::vector<std::uint16_t> &caps) {
    for (std::size_t i = 0; i < caps.size(); ++i) {
        system.nodes.at(i)->insert_card(
            {.id = static_cast<std::uint16_t>(first_card + i),
             .caps = caps[i],
             .input_count = 0x0202});
    }
}

/**
 * Lists the routes in a bridge's state, by the numbers of the bridges.
 *
 * @param system The bridges.
 * @param node The bridge whose state it is.
 * @return For each route, its source, then its destination and input, such as
 * "0>1.1 ", in alphabetical order. A route that is refused has a "!".
 */
std::string routes_in(const System &system, const Node &node) {
    const mad_state &state = node.state();
    const auto number = [&](mad_handle handle) {
        for (std::size_t i = 0; i < system.nodes.size(); ++i) {
            const mad_state_card *card =
                mad_state_find_card(&state, system.nodes[i]->id());
            if (card != nullptr && card->handle.value == handle.value) {
                return std::to_string(i);
            }
        }
        return std::string("?");
    };
    std::vector<std::string> routes;
    for (std::size_t i = 0; i < state.route_count; ++i) {
        const mad_state_route &route = state.routes[i];
        routes.push_back(number(route.source) + ">" + number(route.dest) + "." +
                         std::to_string(route.input) +
                         (route.refused ? "! " : " "));
    }
    std::ranges::sort(routes);
    std::string text;
    for (const std::string &route : routes) {
        text += route;
    }
    return text;
}

/**
 * Lists which cards could be heard if they had audio.
 *
 * @param system The bridges.
 * @return A 1 or a 0 for each bridge.
 */
std::string heard_in(const System &system) {
    std::string text;
    for (const Node *node : system.nodes) {
        text += node->card() != nullptr && node->card()->is_heard() ? "1" : "0";
    }
    return text;
}

/**
 * The INPUT_ENABLE register of a card.
 *
 * @param node The card's bridge.
 * @return Its value.
 */
std::uint16_t inputs_of(const Node &node) {
    return node.card()->look_at(MAD_REG_INPUT_ENABLE);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A system without a mixer or a controller}
 * @WHEN{It starts up, and bridges are lost and come back}
 * @THEN{Every sink plays every source, and goes on doing so}
 * @END_SCENARIO
 */
TEST_CASE("A system without a controller plays by itself") {
    GIVEN("a source, a sink, a source and a sink") {
        System system(1, 4);
        insert_cards(system, {source_caps, sink_caps, source_caps, sink_caps});
        system.plug_in();
        const std::string expected = "0>1.1 0>3.1 2>1.2 2>3.2 ";
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(heard_in(system) == "0000");
        REQUIRE(system.wait_until([&] { return heard_in(system) == "1111"; },
                                  1s) <= 1s);
        REQUIRE(system.settles(system.nodes));

        THEN("everything is routed, enabled and heard") {
            REQUIRE(routes_in(system, *system.nodes[3]) == expected);
            REQUIRE(inputs_of(*system.nodes[0]) == 0);
            REQUIRE(inputs_of(*system.nodes[1]) == 3);
            REQUIRE(system.nodes[1]->state().routes[0].delay == 19);
        }

        for (const std::size_t index : {std::size_t{0}, std::size_t{1}}) {
            WHEN("bridge " + std::to_string(index) +
                 " is unplugged for a minute") {
                Node &node = *system.nodes.at(index);
                node.unplug();
                system.simulation.run_for(60s);

                THEN("its routes stay, and work again once it is back "
                     "(key test 12)") {
                    REQUIRE(routes_in(system, *system.nodes[3]) == expected);
                    node.plug_in();
                    REQUIRE(system.settles(system.nodes));
                    REQUIRE(routes_in(system, *system.nodes[3]) == expected);
                    REQUIRE(heard_in(system) == "1111");
                }
            }

            WHEN("bridge " + std::to_string(index) + " restarts") {
                Node &node = *system.nodes.at(index);
                node.power_off();
                system.simulation.run_for(100ms);
                node.power_on(1s);

                THEN("it plays again") {
                    REQUIRE(system.settles(system.nodes));
                    REQUIRE(routes_in(system, *system.nodes[3]) == expected);
                    REQUIRE(heard_in(system) == "1111");
                    REQUIRE(inputs_of(*system.nodes[1]) == 3);
                }
            }
        }

        WHEN("a card is swapped for another sink") {
            system.nodes[2]->insert_card({.id = 0x0999, .input_count = 0x0202});
            REQUIRE(system.settles(system.nodes));

            THEN("the new card gets the routes of a sink") {
                REQUIRE(routes_in(system, *system.nodes[3]) ==
                        "0>1.1 0>2.1 0>3.1 ");
                REQUIRE(heard_in(system) == "1111");
                REQUIRE(inputs_of(*system.nodes[1]) == 1);
            }
        }

        WHEN("a new bridge with a card is plugged in") {
            Node &added = system.add(99, system.network);
            added.plug_in();
            const Duration waited = system.wait_until(
                [&] { return heard_in(system) == "11111"; }, 5s);

            THEN("it plays without delay, since nobody has settings for it "
                 "(key test 20)") {
                REQUIRE(waited < 1500ms);
                REQUIRE(system.settles(system.nodes));
                REQUIRE(routes_in(system, added) ==
                        "0>1.1 0>3.1 0>4.1 2>1.2 2>3.2 ");
            }
        }
    }

    GIVEN("a source and two sinks that have played for a while") {
        System system(3, 3);
        insert_cards(system, {source_caps, sink_caps, sink_caps});
        system.plug_in();
        const std::string expected = "0>1.1 0>2.1 ";
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        REQUIRE(routes_in(system, *system.nodes[2]) == expected);

        WHEN("a bridge with the lowest bridge ID joins them") {
            const std::vector<Node *> before = system.nodes;
            Node &added = system.add(5, system.network);
            added.plug_in();
            const Duration interrupted = system.wait_until(
                [&] {
                    return !std::ranges::all_of(before, [](const Node *node) {
                        return node->card()->is_heard();
                    });
                },
                10s);

            THEN("nothing is interrupted (key test 9)") {
                REQUIRE(interrupted > 10s);
                REQUIRE(system.settles(system.nodes));
                REQUIRE(routes_in(system, added) == "0>1.1 0>2.1 0>3.1 ");
                REQUIRE(heard_in(system) == "1111");
            }
        }

        WHEN("the switch restarts") {
            system.unplug();
            system.simulation.run_for(20s);
            system.plug_in();

            THEN("every route works again (key test 13)") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(routes_in(system, *system.nodes[2]) == expected);
                REQUIRE(heard_in(system) == "111");
            }
        }
    }

    GIVEN("a source and a sink whose volume has been turned down") {
        constexpr std::uint16_t low_gain = 0x0123;
        System system(4, 2);
        insert_cards(system, {source_caps, sink_caps});
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        for (Node *node : system.nodes) {
            node->change_setting(MAD_REG_GAIN_L, low_gain);
        }
        system.simulation.run_for(1100ms);

        WHEN("the coordinator restarts, and its link takes 10 s") {
            Node &restarted = *system.nodes[0];
            REQUIRE(mad_bridge_is_coordinator(&restarted.bridge()));
            restarted.power_off();
            system.simulation.run_for(100ms);
            restarted.power_on(10s);
            system.simulation.run_for(10s);

            THEN("no routes or settings are lost (key test 15)") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(routes_in(system, restarted) == "0>1.1 ");
                REQUIRE(heard_in(system) == "11");
                for (const Node *node : system.nodes) {
                    REQUIRE(node->card()->look_at(MAD_REG_GAIN_L) == low_gain);
                }
            }
        }
    }

    GIVEN("two sources and two sinks on a network that loses frames") {
        System system(2, 4, {.lost_per_million = 100'000});
        insert_cards(system, {source_caps, sink_caps, source_caps, sink_caps});
        system.plug_in();

        THEN("everything is heard all the same") {
            REQUIRE(
                system.wait_until([&] { return heard_in(system) == "1111"; },
                                  20s) <= 20s);
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system with a mixer, and no controller}
 * @WHEN{Mixers are added and removed}
 * @THEN{One mixer is heard, and it is only replaced when it does not work}
 * @END_SCENARIO
 */
TEST_CASE("A mixer is used without a controller") {
    GIVEN("a source, two mixers and a sink") {
        System system(1, 4);
        insert_cards(system, {source_caps, mixer_caps, mixer_caps, sink_caps});
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        const std::string expected = "0>1.1 1>3.1 ";
        REQUIRE(routes_in(system, *system.nodes[0]) == expected);
        REQUIRE(heard_in(system) == "1101");

        WHEN("the mixer in use is unplugged, and a new one plugged in") {
            system.nodes[1]->unplug();
            system.simulation.run_for(5s);
            REQUIRE(routes_in(system, *system.nodes[0]) == expected);
            Node &added = system.add(99, system.network);
            added.insert_card({.id = 0x0200, .caps = mixer_caps});
            added.plug_in();
            system.simulation.run_for(5s);

            THEN("the new one takes over, and keeps its place") {
                const std::string changed = "0>4.1 4>3.1 ";
                REQUIRE(routes_in(system, *system.nodes[0]) == changed);
                system.nodes[1]->plug_in();
                REQUIRE(system.settles(system.nodes));
                REQUIRE(routes_in(system, *system.nodes[0]) == changed);
                REQUIRE(heard_in(system) == "10011");
            }
        }

        WHEN("a new mixer is plugged in while the first works") {
            Node &added = system.add(99, system.network);
            added.insert_card({.id = 0x0200, .caps = mixer_caps});
            added.plug_in();
            system.simulation.run_for(5s);

            THEN("it stays disabled") {
                REQUIRE(routes_in(system, *system.nodes[0]) == expected);
                REQUIRE(heard_in(system) == "11010");
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
