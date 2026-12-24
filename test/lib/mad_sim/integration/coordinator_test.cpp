/**
 * @file
 * @test
 * Several bridges choosing a coordinator and keeping one shared state. The
 * key tests that are mentioned are those in section 11 of the transport
 * specification.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/routes.h"
#include "mad_sim/mad_sim.h"

#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_coordinator Coordinator
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/**
 * A coordinator that follows a script instead of running the library. It
 * hands out a state with routes that the default setup would not make, and
 * leaves the real bridges to carry it on.
 */
class ScriptedCoordinator {
  public:
    /**
     * Makes a state that lists the bridges' cards, with a route from the
     * first card to each of the others.
     *
     * @param system The system to hand it to.
     * @param is_chosen Whether it says that a user has decided on the state.
     */
    explicit ScriptedCoordinator(System &system, bool is_chosen = false)
        : system_(system),
          port_(system.network.add_port([](const Frame & /*frame*/) {})) {
        state_.version = {1, 1, id_};
        state_.rate = 480;
        state_.host_status = MAD_HOST_STARTUP_COMPLETE;
        state_.on = true;
        state_.is_chosen = is_chosen;
        for (std::size_t i = 0; i < system.nodes.size(); ++i) {
            const mad_bridge &bridge = system.nodes[i]->bridge();
            mad_state_card &card = state_.cards[state_.card_count++];
            card.bridge = bridge.config.id;
            card.handle.value = handle(i);
            card.card = bridge.card.identity;
            card.abilities = bridge.config.abilities;
            card.present = true;
            card.ready = true;
            if (i > 0) {
                state_.routes[state_.route_count++] = {.dest = {handle(i)},
                                                       .input = 1,
                                                       .align_group = 0,
                                                       .source = {handle(0)},
                                                       .delay_request_us = 0,
                                                       .delay = 0,
                                                       .refused = true};
            }
        }
        mad_routes_plan(&state_);
    }

    /**
     * The handle it gives to a card. They are nothing like the ones that
     * the library would pick, so it shows if they are lost.
     *
     * @param index Which bridge the card is on.
     * @return The handle.
     */
    static std::uint16_t handle(std::size_t index) {
        return static_cast<std::uint16_t>(0x4000 - index);
    }

    /** Coordinates the bridges for 3 s, then disappears. */
    void run() {
        system_.network.set_plugged_in(port_, true);
        for (int i = 0; i < 12; ++i) {
            mad_coordinator_message announcement{};
            announcement.sender = {id_, false, true, false, state_.is_chosen};
            announcement.held = state_.version;
            announcement.followers = 100;
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(
                mad_write_coordinator_frame(&announcement, frame.data()));
            system_.network.send(port_, frame);

            const mad_state_envelope envelope{id_, {}, 0};
            for (std::uint8_t part = 0;
                 part < mad_state_part_count(&state_, nullptr); ++part) {
                frame.resize(MAD_CONTROL_FRAME_MAX);
                frame.resize(mad_write_state_frame(&state_, nullptr, part,
                                                   &envelope, frame.data()));
                system_.network.send(port_, frame);
            }
            system_.simulation.run_for(250ms);
        }
        system_.network.set_plugged_in(port_, false);
    }

    /**
     * Whether a bridge still has every handle and route.
     *
     * @param node The bridge.
     * @return Whether it does.
     */
    [[nodiscard]] bool survives_in(const Node &node) const {
        const mad_state &state = node.state();
        if (state.route_count != state_.route_count ||
            state.is_chosen != state_.is_chosen) {
            return false;
        }
        for (std::size_t i = 0; i < state.route_count; ++i) {
            if (state.routes[i].dest.value != state_.routes[i].dest.value ||
                state.routes[i].source.value != state_.routes[i].source.value ||
                state.routes[i].delay != state_.routes[i].delay) {
                return false;
            }
        }
        return std::ranges::all_of(system_.nodes, [&](const Node *other) {
            const mad_bridge_id id = other->bridge().config.id;
            const mad_state_card *now = mad_state_find_card(&state, id);
            const mad_state_card *then = mad_state_find_card(&state_, id);
            return now != nullptr && now->handle.value == then->handle.value;
        });
    }

  private:
    /** The system it coordinates. */
    System &system_;

    /** Its port on the switch. */
    PortId port_;

    /** Its bridge ID, which is higher than any other. */
    mad_bridge_id id_{numbered_bridge_id(0xFFFF)};

    /** The state it hands out. */
    mad_state state_{};
};

/**
 * What a bridge's state says about a card.
 *
 * @param node The bridge that is asked.
 * @param about The bridge that the card is on.
 * @return The card's entry, or nullptr if there is none.
 */
const mad_state_card *listed(const Node &node, const Node &about) {
    return mad_state_find_card(&node.state(), about.bridge().config.id);
}

/**
 * Whether a bridge reports that it is cut off.
 *
 * @param node The bridge.
 * @return Whether it does.
 */
bool is_cut_off(const Node &node) {
    return (mad_bridge_host_status(&node.bridge()) & MAD_HOST_CUT_OFF) != 0;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Four bridges with a card each}
 * @WHEN{They start at the same time}
 * @THEN{The one with the lowest bridge ID coordinates them, every card is
 * listed in order, and startup completes}
 * @END_SCENARIO
 */
TEST_CASE("Bridges start up as one system") {
    GIVEN("four bridges with a card each") {
        System system(1, 4);

        WHEN("they start at the same time") {
            system.plug_in();
            system.simulation.run_for(1900ms);
            REQUIRE(agreed_coordinator(system.nodes) == nullptr);
            REQUIRE(system.starts_up(system.nodes));

            THEN("the lowest bridge ID coordinates and every card is listed") {
                REQUIRE(agreed_coordinator(system.nodes) == system.nodes[0]);
                const mad_state &state = system.nodes[3]->state();
                REQUIRE_FALSE(state.is_new);
                REQUIRE(state.on);
                REQUIRE(state.rate == 480);
                REQUIRE(state.card_count == 4);
                for (std::uint16_t i = 0; i < 4; ++i) {
                    CAPTURE(i);
                    REQUIRE(state.cards[i].card.id == first_card + i);
                    REQUIRE(state.cards[i].present);
                    REQUIRE(state.cards[i].ready);
                    REQUIRE(state.cards[i].handle.value != 0);
                }
                REQUIRE(system.settles(system.nodes));
            }
        }

        WHEN("one is switched on much later") {
            Node &late = *system.nodes[0];
            late.power_off();
            system.plug_in();
            const std::span others = std::span(system.nodes).subspan(1);
            REQUIRE(system.starts_up(others));
            const Node *coordinator = agreed_coordinator(others);
            const auto generation = coordinator->state().version.generation;
            late.power_on(100ms);

            THEN("it joins without replacing the coordinator (key test 9)") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(agreed_coordinator(system.nodes) == coordinator);
                REQUIRE(coordinator->state().version.generation == generation);
                REQUIRE(listed(*coordinator, late)->ready);
            }
        }
    }

    GIVEN("a bridge that is alone") {
        System system(2, 1);
        system.plug_in();

        WHEN("a long time passes") {
            system.simulation.run_for(60s);

            THEN("it coordinates itself but startup never completes") {
                const Node &alone = *system.nodes[0];
                REQUIRE(mad_bridge_is_coordinator(&alone.bridge()));
                REQUIRE(alone.state().is_new);
                REQUIRE(alone.state().card_count == 1);
                REQUIRE(mad_bridge_host_status(&alone.bridge()) == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running system with routes, with many different seeds}
 * @WHEN{The coordinator is unplugged for a minute}
 * @THEN{Another takes over within 1.5 s, and everything is as before once
 * it returns}
 * @END_SCENARIO
 */
TEST_CASE("Another bridge takes over from a lost coordinator") {
    GIVEN("a running system with routes, with many different seeds") {
        Duration slowest{};
        for (std::uint64_t seed = 0; seed < 10; ++seed) {
            CAPTURE(seed);
            System system(seed, 4);
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(system.nodes));
            REQUIRE(script.survives_in(*system.nodes[3]));
            Node *lost = agreed_coordinator(system.nodes);
            REQUIRE(lost == system.nodes[0]);

            lost->unplug();
            const std::span others = std::span(system.nodes).subspan(1);
            const Duration taken = system.wait_until(
                [&] {
                    const Node *next = agreed_coordinator(others);
                    return next != nullptr &&
                           next->state().version.coordinator.bytes[5] == 20;
                },
                5s);
            slowest = std::max(slowest, taken);
            REQUIRE(agreed_coordinator(others) == system.nodes[1]);
            system.simulation.run_for(4s);
            REQUIRE(is_one_system(others));
            REQUIRE_FALSE(listed(*system.nodes[3], *lost)->present);
            REQUIRE(script.survives_in(*system.nodes[3]));

            system.simulation.run_for(56s);
            lost->plug_in();
            REQUIRE(system.settles(system.nodes));
            REQUIRE(agreed_coordinator(system.nodes) == system.nodes[1]);
            REQUIRE(listed(*system.nodes[3], *lost)->ready);
            REQUIRE(script.survives_in(*lost));
        }

        WHEN("the coordinator has been unplugged for each") {
            THEN("another took over within 1.5 s (key tests 8 and 12)") {
                REQUIRE(slowest <= 1500ms);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running system with routes}
 * @WHEN{Bridges are lost in ways that leave some of them alone}
 * @THEN{None takes over while it is alone, and no route is lost}
 * @END_SCENARIO
 */
TEST_CASE("A bridge that is cut off keeps its state and waits") {
    GIVEN("a system of two bridges with a route") {
        System system(3, 2);
        system.simulation.run_for(1s);
        ScriptedCoordinator script(system);
        system.plug_in();
        script.run();
        REQUIRE(system.settles(system.nodes));
        Node &first = *system.nodes[0];
        Node &second = *system.nodes[1];
        REQUIRE(agreed_coordinator(system.nodes) == &first);

        WHEN("the coordinator restarts and its link takes 10 s to come up") {
            first.power_off();
            system.simulation.run_for(100ms);
            first.power_on(10s);
            system.simulation.run_for(9s);

            THEN("the other waits, and no route is lost (key test 15)") {
                REQUIRE(is_cut_off(second));
                REQUIRE_FALSE(mad_bridge_is_coordinator(&second.bridge()));
                REQUIRE(script.survives_in(second));
                REQUIRE(mad_bridge_is_coordinator(&first.bridge()));
                REQUIRE(first.state().is_new);

                REQUIRE(system.settles(system.nodes));
                REQUIRE_FALSE(is_cut_off(second));
                REQUIRE(script.survives_in(first));
                REQUIRE(script.survives_in(second));
                REQUIRE_FALSE(first.state().is_new);
            }
        }

        WHEN("the coordinator restarts quickly") {
            first.power_off();
            first.power_on();

            THEN("no route is lost") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(script.survives_in(first));
            }
        }

        WHEN("the other bridge restarts") {
            second.power_off();
            second.power_on(1s);

            THEN("it gets the routes back from the coordinator") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(agreed_coordinator(system.nodes) == &first);
                REQUIRE(script.survives_in(second));
            }
        }
    }

    GIVEN("a system of four bridges with routes") {
        System system(4, 4);
        system.simulation.run_for(1s);
        ScriptedCoordinator script(system);
        system.plug_in();
        script.run();
        REQUIRE(system.settles(system.nodes));

        WHEN("the switch restarts") {
            system.unplug();
            system.simulation.run_for(20s);
            const auto cut_off =
                std::ranges::count_if(system.nodes, [](const Node *node) {
                    return is_cut_off(*node);
                });
            system.plug_in();

            THEN("all routes come back by themselves (key test 13)") {
                REQUIRE(cut_off == 3);
                REQUIRE(system.settles(system.nodes));
                REQUIRE(script.survives_in(*system.nodes[3]));
                REQUIRE(
                    std::ranges::none_of(system.nodes, [](const Node *node) {
                        return is_cut_off(*node);
                    }));
            }
        }

        WHEN("the coordinator is lost while the switch restarts") {
            system.unplug();
            system.nodes[0]->power_off();
            system.simulation.run_for(20s);
            const std::span others = std::span(system.nodes).subspan(1);
            int most = 0;
            for (Node *node : others) {
                node->plug_in();
            }
            for (int i = 0; i < 5000; ++i) {
                system.simulation.run_for(1ms);
                most = std::max(most, static_cast<int>(std::ranges::count_if(
                                          others, [](const Node *node) {
                                              return mad_bridge_is_coordinator(
                                                  &node->bridge());
                                          })));
            }

            THEN("exactly one of the others takes over") {
                REQUIRE(most == 1);
                REQUIRE(system.settles(others));
                REQUIRE(script.survives_in(*system.nodes[3]));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Two running systems of different sizes on separate switches}
 * @WHEN{A cable joins the switches}
 * @THEN{One coordinator and one clock remain, and the larger system keeps
 * its routes}
 * @END_SCENARIO
 */
TEST_CASE("Two systems that meet become one") {
    GIVEN("two running systems of different sizes") {
        for (std::uint64_t seed = 0; seed < 5; ++seed) {
            CAPTURE(seed);
            System system(seed, 3);
            Switch &small = system.simulation.add_switch();
            Switch &large = system.network;
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system);
            const std::vector<Node *> large_nodes = system.nodes;
            // The smaller system has the lowest bridge IDs, so that it is
            // the size that decides.
            system.add(1, small);
            system.add(2, small);
            const std::span small_nodes = std::span(system.nodes).subspan(3);
            const Trunk to_large(system.simulation.add_switch(), large);
            Trunk between(small, large);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(large_nodes));
            REQUIRE(system.settles(small_nodes));
            Node *coordinator = agreed_coordinator(large_nodes);
            REQUIRE(small_nodes[0]->clock().now().ns !=
                    coordinator->clock().now().ns);

            between.plug_in();
            REQUIRE(system.settles(system.nodes, 15s));
            REQUIRE(agreed_coordinator(system.nodes) == coordinator);
            const mad_state &state = small_nodes[0]->state();
            REQUIRE(state.card_count == 5);
            REQUIRE(state.route_count == 2);
            REQUIRE(state.routes[0].source.value ==
                    ScriptedCoordinator::handle(0));

            between.unplug();
            REQUIRE(system.settles(large_nodes, 15s));
            REQUIRE(system.settles(small_nodes, 15s));
            between.plug_in();
            REQUIRE(system.settles(system.nodes, 15s));
            REQUIRE(agreed_coordinator(system.nodes) == coordinator);
        }

        WHEN("a cable has joined the switches") {
            THEN("each pair became one system (key test 10)") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system of three bridges with routes that a user chose, with many
 * different seeds}
 * @WHEN{One is unplugged, the others restart with nothing, and it returns}
 * @THEN{The routes come back, unless a new card would fall silent}
 * @END_SCENARIO
 */
TEST_CASE("A setup that a user chose is brought back") {
    GIVEN("systems whose routes only survive in an unplugged bridge") {
        for (std::uint64_t seed = 0; seed < 12; ++seed) {
            CAPTURE(seed);
            System system(seed, 3);
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system, true);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(system.nodes));

            Node *kept = system.nodes[seed % 3];
            std::vector<Node *> others = system.nodes;
            std::erase(others, kept);
            kept->unplug();
            system.simulation.run_for(5s);
            for (Node *node : others) {
                node->power_off();
                node->power_on(100ms);
            }
            REQUIRE(system.starts_up(others, 20s));
            REQUIRE(others[0]->state().route_count == 0);
            const bool has_new_card = seed % 4 == 3;
            if (has_new_card) {
                others[0]->insert_card({.id = 0x0999});
                system.simulation.run_for(2s);
            }

            kept->plug_in();
            REQUIRE(system.settles(system.nodes));
            REQUIRE(script.survives_in(*kept) == !has_new_card);
            REQUIRE(script.survives_in(*others[0]) == !has_new_card);
            REQUIRE(std::ranges::all_of(system.nodes, [&](const Node *node) {
                return listed(*kept, *node)->ready;
            }));
        }

        WHEN("that bridge has returned to each") {
            THEN("the routes came back, unless there was a new card "
                 "(key test 18)") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system of three bridges, with many different seeds}
 * @WHEN{One is unplugged, the others restart with nothing, and it returns}
 * @THEN{All hold the same state, even if the old and the new one have the same
 * numbers}
 * @END_SCENARIO
 *
 * @internal
 * The coordinator counts from 1 again, so its new state can get the generation
 * and change number of the one that the unplugged bridge still holds.
 */
TEST_CASE("A state from before a restart does not pass for the new one") {
    GIVEN("systems in which one bridge missed the restart of the others") {
        int same_numbers = 0;
        for (std::uint64_t seed = 0; seed < 30; ++seed) {
            CAPTURE(seed);
            System system(seed, 3);
            // Without a card, its return is no reason to change the state.
            Node *kept = system.nodes[2];
            kept->remove_card();
            system.plug_in();
            REQUIRE(system.settles(system.nodes));

            const std::span others = std::span(system.nodes).first(2);
            kept->unplug();
            for (Node *node : others) {
                node->power_off();
            }
            others[1]->insert_card({.id = 0x0999});
            for (Node *node : others) {
                node->power_on(100ms);
            }
            REQUIRE(system.starts_up(others, 20s));
            system.simulation.run_for(1s);
            const mad_state_version before = kept->state().version;
            const mad_state_version now = others[0]->state().version;
            same_numbers +=
                static_cast<int>(before.generation == now.generation &&
                                 before.change == now.change &&
                                 mad_bridge_id_compare(before.coordinator,
                                                       now.coordinator) == 0);

            kept->plug_in();
            REQUIRE(system.settles(system.nodes));
            REQUIRE(is_one_system(system.nodes));
        }
        CAPTURE(same_numbers);
        REQUIRE(same_numbers > 0);

        WHEN("that bridge has returned to each") {
            THEN("all of them hold the same state") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Three bridges with a chosen setup, in which the cards have volumes of
 * their own and one is disabled, with different seeds}
 * @WHEN{One is unplugged, the others restart with nothing, and it returns}
 * @THEN{Every card has its settings back, except for a volume that has been
 * changed since}
 * @END_SCENARIO
 */
TEST_CASE("The settings of a chosen setup are brought back") {
    GIVEN("systems whose settings only survive in an unplugged bridge") {
        constexpr std::uint16_t new_gain = 0x0777;
        const auto gain_of = [](const Node &node) {
            return node.card()->look_at(MAD_REG_GAIN_L);
        };
        const auto control_of = [](const Node &node) {
            return node.card()->look_at(MAD_REG_CONTROL);
        };
        for (std::uint64_t seed = 0; seed < 6; ++seed) {
            CAPTURE(seed);
            System system(seed, 3);
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system, true);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(system.nodes));

            Node *kept = system.nodes[seed % 3];
            std::vector<Node *> others = system.nodes;
            std::erase(others, kept);
            // The card that stays disabled is one that the default setup
            // enables.
            for (std::size_t i = 0; i < 3; ++i) {
                Node &node = *system.nodes[i];
                node.change_setting(MAD_REG_GAIN_L,
                                    static_cast<std::uint16_t>(0x100 + i));
                node.change_setting(MAD_REG_CONTROL, &node == others[0]
                                                         ? 0
                                                         : MAD_CONTROL_ENABLE);
            }
            system.simulation.run_for(2s);
            kept->unplug();
            system.simulation.run_for(5s);
            for (Node *node : others) {
                node->power_off();
                node->power_on(100ms);
            }
            REQUIRE(system.starts_up(others, 20s));
            system.simulation.run_for(1s);
            REQUIRE((control_of(*others[0]) & MAD_CONTROL_ENABLE) != 0);
            REQUIRE(gain_of(*others[0]) == 0x7FFF);
            const bool is_changed = seed >= 3;
            if (is_changed) {
                others[1]->change_setting(MAD_REG_GAIN_L, new_gain);
                system.simulation.run_for(1100ms);
            }

            kept->plug_in();
            REQUIRE(system.settles(system.nodes));
            system.simulation.run_for(1s);
            for (std::size_t i = 0; i < 3; ++i) {
                CAPTURE(i);
                const Node &node = *system.nodes[i];
                const bool keeps_new = is_changed && &node == others[1];
                REQUIRE(gain_of(node) == (keeps_new ? new_gain : 0x100 + i));
                REQUIRE(((control_of(node) & MAD_CONTROL_ENABLE) != 0) ==
                        (&node != others[0]));
            }
        }

        WHEN("that bridge has returned to each") {
            THEN("every card has its settings back (key test 18)") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system with a chosen setup, split in two, with many different
 * seeds}
 * @WHEN{The smaller half restarts with nothing, and a cable joins them again}
 * @THEN{Every card of the smaller half has its settings back}
 * @END_SCENARIO
 *
 * @internal
 * Both halves have a coordinator, and either may hear of the other's state
 * first. The one that stops must not leave its cards without their settings.
 */
TEST_CASE("Settings are brought back when two systems meet") {
    GIVEN("systems of which the smaller half has restarted") {
        for (std::uint64_t seed = 0; seed < 30; ++seed) {
            CAPTURE(seed);
            System system(seed, 3);
            Switch &other = system.simulation.add_switch();
            system.add(5, other);
            system.add(35, other);
            Trunk between(system.network, other);
            between.plug_in();
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system, true);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(system.nodes));
            for (Node *node : system.nodes) {
                node->change_setting(MAD_REG_GAIN_L, 0x0123);
            }
            system.simulation.run_for(2s);

            between.unplug();
            const std::span restarted = std::span(system.nodes).subspan(3);
            for (Node *node : restarted) {
                node->power_off();
                node->power_on(100ms);
            }
            REQUIRE(system.starts_up(restarted, 20s));
            system.simulation.run_for(1s);
            for (const Node *node : restarted) {
                REQUIRE(node->card()->look_at(MAD_REG_GAIN_L) == 0x7FFF);
                REQUIRE(node->card()->look_at(MAD_REG_CONTROL) != 0);
            }

            between.plug_in();
            REQUIRE(system.settles(system.nodes));
            system.simulation.run_for(1s);
            REQUIRE(script.survives_in(*restarted.front()));
            for (const Node *node : system.nodes) {
                REQUIRE(node->card()->look_at(MAD_REG_GAIN_L) == 0x0123);
                REQUIRE((node->card()->look_at(MAD_REG_CONTROL) &
                         MAD_CONTROL_ENABLE) == 0);
            }
        }

        WHEN("each has been joined again") {
            THEN("every card has its settings back") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Three bridges that work together}
 * @WHEN{A bridge that speaks another version joins them}
 * @THEN{Its card is reported, and nothing else is disturbed}
 * @END_SCENARIO
 */
TEST_CASE("A bridge of another version is only reported") {
    GIVEN("a source and two sinks that work together") {
        System system(1, 3);
        for (std::size_t i = 0; i < 3; ++i) {
            system.nodes[i]->insert_card(
                {.id = static_cast<std::uint16_t>(first_card + i),
                 .caps = i == 0 ? MAD_CAP_AUDIO_SOURCE : MAD_CAP_AUDIO_SINK});
        }
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        const mad_state before = system.nodes[0]->state();
        REQUIRE(before.route_count > 0);

        WHEN("a bridge that speaks a newer version joins them") {
            const mad_bridge_id id = numbered_bridge_id(5);
            const PortId port =
                system.network.add_port([](const Frame & /*frame*/) {});
            system.network.set_plugged_in(port, true);
            mad_bridge_message message{};
            message.sender = {id, true, false, false, false};
            Frame frame(MAD_BRIDGE_FRAME_SIZE);
            mad_write_bridge_frame(&message, frame.data());
            frame[14] = MAD_PROTOCOL_VERSION + 1;
            bool is_heard = true;
            for (int i = 0; i < 5; ++i) {
                system.network.send(port, frame);
                system.simulation.run_for(1s);
                is_heard &=
                    std::ranges::all_of(system.nodes, [](const Node *node) {
                        return node->card()->is_heard();
                    });
            }

            THEN("its card is listed with reason 4 (key test 11)") {
                REQUIRE(is_one_system(system.nodes));
                REQUIRE(is_heard);
                const mad_state &after = system.nodes[0]->state();
                const mad_state_card *entry = mad_state_find_card(&after, id);
                REQUIRE(entry != nullptr);
                REQUIRE(entry->faults == 1U << MAD_FAULT_VERSION);
                REQUIRE(after.version.generation == before.version.generation);
                REQUIRE(after.route_count == before.route_count);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A small system that a user has set up, and a larger one that nobody
 * has touched}
 * @WHEN{A cable joins them}
 * @THEN{The setup of the small one does not replace that of the larger one}
 * @END_SCENARIO
 */
TEST_CASE("A setup does not silence another system") {
    GIVEN("a small system with a chosen setup and a larger one without") {
        System system(1, 2);
        const std::vector<Node *> small_nodes = system.nodes;
        system.simulation.run_for(1s);
        ScriptedCoordinator script(system, true);
        Switch &large = system.simulation.add_switch();
        system.add(100, large);
        system.add(110, large);
        system.add(120, large);
        const std::span large_nodes = std::span(system.nodes).subspan(2);
        Trunk between(system.network, large);
        system.plug_in();
        script.run();
        REQUIRE(system.settles(small_nodes));
        REQUIRE(small_nodes[0]->state().is_chosen);
        REQUIRE(small_nodes[0]->state().route_count == 1);
        REQUIRE(system.starts_up(large_nodes));
        const mad_state before = large_nodes[0]->state();

        WHEN("a cable joins them") {
            between.plug_in();
            REQUIRE(system.settles(system.nodes, 15s));

            THEN("the larger one is as it was, with two more cards "
                 "(key test 19)") {
                const mad_state &after = small_nodes[0]->state();
                REQUIRE(after.card_count == 5);
                REQUIRE(after.route_count == 0);
                REQUIRE_FALSE(after.is_chosen);
                for (const Node *node : large_nodes) {
                    REQUIRE(node->card()->is_heard());
                    const mad_bridge_id id = node->bridge().config.id;
                    REQUIRE(
                        mad_state_card_equal(mad_state_find_card(&before, id),
                                             mad_state_find_card(&after, id)));
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running system with routes}
 * @WHEN{A card is removed, returns, or is swapped for another}
 * @THEN{Its handle stays, and its routes go only if it is a different card}
 * @END_SCENARIO
 */
TEST_CASE("The card list follows the cards") {
    GIVEN("a running system with routes") {
        System system(5, 3);
        system.simulation.run_for(1s);
        ScriptedCoordinator script(system);
        system.plug_in();
        script.run();
        REQUIRE(system.settles(system.nodes));
        Node &changed = *system.nodes[1];
        const Node &observer = *system.nodes[2];

        WHEN("a card is removed and plugged in again") {
            changed.remove_card();
            system.simulation.run_for(1s);
            const mad_state_card gone = *listed(observer, changed);
            changed.insert_card({.id = first_card + 1});
            system.simulation.run_for(2s);

            THEN("it was absent, and has its handle and routes back") {
                REQUIRE_FALSE(gone.present);
                REQUIRE(gone.handle.value == ScriptedCoordinator::handle(1));
                REQUIRE(listed(observer, changed)->ready);
                REQUIRE(script.survives_in(observer));
            }
        }

        WHEN("another card takes its place") {
            changed.insert_card({.id = 0x0999});
            system.simulation.run_for(2s);

            THEN("it has the same handle, and only its routes are gone") {
                const mad_state_card *card = listed(observer, changed);
                REQUIRE(card->card.id == 0x0999);
                REQUIRE(card->handle.value == ScriptedCoordinator::handle(1));
                REQUIRE(observer.state().route_count == 1);
                REQUIRE(observer.state().routes[0].dest.value ==
                        ScriptedCoordinator::handle(2));
            }
        }

        WHEN("a card stops answering") {
            changed.card()->break_down();
            system.simulation.run_for(3s);

            THEN("its fault is listed, and it is still present") {
                const mad_state_card *card = listed(observer, changed);
                REQUIRE(card->present);
                REQUIRE_FALSE(card->ready);
                REQUIRE(card->faults == 1 << MAD_FAULT_NO_ANSWER);
                REQUIRE(card->card.id == first_card + 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running system}
 * @WHEN{A bridge joins that is too small for it, or that it has no room for}
 * @THEN{That is reported, and disturbs nothing else}
 * @END_SCENARIO
 *
 * @internal
 * Key test 21. The bridge that joins has the lowest bridge ID, so it would
 * be the first to take over if it were allowed to.
 */
TEST_CASE("A bridge that does not fit disturbs nothing") {
    GIVEN("17 bridges, and one with a CAPACITY of 1") {
        System system(1, 17);
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        const std::vector<Node *> others = system.nodes;
        const mad_state before = others[1]->state();
        Node &small = system.add(5, system.network, {}, 1);

        WHEN("it joins") {
            // It becomes the clock master, which needs no CAPACITY.
            small.plug_in();
            system.simulation.run_for(5s);

            THEN("every other bridge sees its fault, and nothing else") {
                REQUIRE(agreed_coordinator(others) == others[0]);
                REQUIRE(std::ranges::all_of(others, [&](const Node *other) {
                    return mad_state_version_equal(other->state().version,
                                                   others[0]->state().version);
                }));
                REQUIRE(mad_bridge_is_too_small(&small.bridge()));
                REQUIRE(listed(*others[1], small)->faults ==
                        1 << MAD_FAULT_VERSION);
                const mad_state &after = others[1]->state();
                REQUIRE(after.card_count == 18);
                REQUIRE(after.host_status == before.host_status);
                for (const Node *other : others) {
                    const mad_bridge_id id = other->bridge().config.id;
                    REQUIRE(
                        mad_state_card_equal(mad_state_find_card(&before, id),
                                             mad_state_find_card(&after, id)));
                }
            }

            THEN("it does not take over when the coordinator is lost") {
                others[0]->unplug();
                system.simulation.run_for(5s);
                REQUIRE(agreed_coordinator(std::span(others).subspan(1)) ==
                        others[1]);
                REQUIRE_FALSE(mad_bridge_is_coordinator(&small.bridge()));
            }
        }
    }

    GIVEN("16 bridges with a CAPACITY of 1, and a larger one") {
        System system(1, 0);
        for (std::uint16_t i = 0; i < 16; ++i) {
            system.add(static_cast<std::uint16_t>(10 * (i + 1)), system.network,
                       {}, 1);
        }
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        const mad_state before = system.nodes[1]->state();
        REQUIRE((before.host_status & MAD_HOST_FULL) == 0);
        Node &large = system.add(5, system.network);

        WHEN("the larger one joins") {
            large.plug_in();
            system.simulation.run_for(5s);

            THEN("its card is left out, and the others stay as they were") {
                REQUIRE(system.settles(system.nodes));
                REQUIRE(agreed_coordinator(system.nodes) == system.nodes[0]);
                const mad_state &after = system.nodes[1]->state();
                REQUIRE(after.host_status ==
                        (before.host_status | MAD_HOST_FULL));
                REQUIRE(after.card_count == 16);
                for (std::size_t i = 0; i < 16; ++i) {
                    REQUIRE(mad_state_card_equal(&before.cards[i],
                                                 &after.cards[i]));
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{20 bridges with a CAPACITY of 1}
 * @WHEN{They start at the same time}
 * @THEN{16 of them become a system, and the others are left out}
 * @END_SCENARIO
 */
TEST_CASE("Too many small bridges still become one system") {
    GIVEN("20 bridges with a CAPACITY of 1") {
        System system(1, 0);
        for (std::uint16_t i = 0; i < 20; ++i) {
            system.add(static_cast<std::uint16_t>(10 * (i + 1)), system.network,
                       {}, 1);
        }

        WHEN("they start at the same time") {
            system.plug_in();

            THEN("16 cards are listed without a fault") {
                REQUIRE(system.starts_up(system.nodes));
                REQUIRE(system.settles(system.nodes));
                const mad_state &state = system.nodes[0]->state();
                REQUIRE((state.host_status & MAD_HOST_FULL) != 0);
                REQUIRE(state.card_count == 16);
                for (std::size_t i = 0; i < 16; ++i) {
                    REQUIRE(state.cards[i].ready);
                    REQUIRE(state.cards[i].faults == 0);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Systems on bad cables, with many different seeds}
 * @WHEN{Bridges are unplugged, and in half of the systems restarted, at
 * random for a minute}
 * @THEN{They become one system again, with every route if none restarted}
 * @END_SCENARIO
 *
 * @internal
 * Restarts can lose the routes for good, if every bridge that still has
 * them restarts before it can pass them on.
 */
TEST_CASE("A system recovers from whatever happens to it") {
    GIVEN("systems on bad cables, with many different seeds") {
        for (std::uint64_t seed = 0; seed < 20; ++seed) {
            CAPTURE(seed);
            System system(seed, 5, {.lost_per_million = 10'000});
            system.simulation.run_for(1s);
            ScriptedCoordinator script(system);
            system.plug_in();
            script.run();
            REQUIRE(system.settles(system.nodes, 20s));
            REQUIRE(script.survives_in(*system.nodes[0]));

            const bool restarts = seed % 2 != 0;
            Random random(seed);
            for (int i = 0; i < 60; ++i) {
                Node &node = *system.nodes[random.below(
                    std::uint64_t{system.nodes.size()})];
                switch (random.below(std::uint64_t{4})) {
                case 0:
                    node.unplug();
                    break;
                case 1:
                    if (restarts) {
                        node.power_off();
                        node.power_on(random.below(Duration(3s)));
                    } else {
                        node.unplug();
                    }
                    break;
                default:
                    node.plug_in();
                    break;
                }
                system.simulation.run_for(random.below(Duration(2s)));
            }
            system.plug_in();

            REQUIRE(system.settles(system.nodes, 30s));
            REQUIRE((restarts || script.survives_in(*system.nodes[0])));
            REQUIRE(std::ranges::all_of(system.nodes, [&](const Node *node) {
                return node->state().card_count == 5;
            }));
        }

        WHEN("each has been through a minute of trouble") {
            THEN("each is one system again") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
