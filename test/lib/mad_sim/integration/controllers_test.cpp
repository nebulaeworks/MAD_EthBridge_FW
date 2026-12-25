/**
 * @file
 * @test
 * Whole systems that are run from a controller card. The key tests that are
 * mentioned are those in section 11 of the transport specification, unless they
 * are said to be the card contract's.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "desk.h"
#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_controllers Controllers
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** A volume that no card starts with. */
constexpr std::uint16_t low_gain = 0x0123;

/** The rates of the cards that play audio. */
constexpr std::uint16_t two_rates = MAD_RATE_48000 | MAD_RATE_96000;

/**
 * Three bridges, with a source, a sink and a controller.
 */
struct Studio : System {
    /**
     * Starts the bridges, and lets the controller list the cards.
     *
     * @param seed Decides everything that is left to chance.
     * @param link How their cables behave.
     */
    explicit Studio(std::uint64_t seed = 1, LinkConfig link = {})
        : System(seed, 3, link), desk(*this, *nodes[2]) {
        nodes[0]->insert_card({.id = first_card,
                               .caps = MAD_CAP_AUDIO_SOURCE,
                               .rates = two_rates,
                               .input_count = 0});
        nodes[1]->insert_card({.id = first_card + 1,
                               .caps = MAD_CAP_AUDIO_SINK,
                               .rates = two_rates,
                               .input_count = 0x0202});
        plug_in();
        REQUIRE(starts_up(nodes, 20s));
        REQUIRE(settles(nodes, 20s));
        const std::vector<std::uint16_t> handles = desk.list_cards();
        REQUIRE(handles.size() == 3);
        source = handles[0];
        sink = handles[1];
        own = handles[2];
    }

    /** The controller. */
    Desk desk;

    /** The handles of the three cards. */
    std::uint16_t source{};
    std::uint16_t sink{};
    std::uint16_t own{};
};

/**
 * The register of a card.
 *
 * @param node The card's bridge.
 * @param address The register.
 * @return Its value.
 */
std::uint16_t reg_of(const Node *node, std::uint8_t address) {
    return node->card()->look_at(address);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A source, a sink and a controller that work together}
 * @WHEN{The controller reads and changes things}
 * @THEN{It finds what is there, and every bridge has what it changed}
 * @END_SCENARIO
 */
TEST_CASE("A controller runs a system") {
    GIVEN("a source, a sink and a controller") {
        Studio studio;
        Desk &desk = studio.desk;

        THEN("the controller finds the cards") {
            REQUIRE(desk.host(MAD_HOST_REG_ID) == MAD_HOST_ID_VALUE);
            REQUIRE(desk.host(MAD_HOST_REG_SELF_HANDLE) == studio.own);
            REQUIRE(desk.look_at(studio.source, MAD_REG_ID) == first_card);
            REQUIRE(desk.look_at(studio.sink, MAD_REG_ID) == first_card + 1);
            REQUIRE(desk.look_at(studio.own, MAD_REG_CAPS) == MAD_CAP_HID);
            REQUIRE(desk.host(MAD_HOST_REG_STATUS) ==
                    MAD_HOST_STARTUP_COMPLETE);
        }

        THEN("it does not limit the sample rate (key test 11 of the card "
             "contract)") {
            REQUIRE(desk.host(MAD_HOST_REG_RATE_IN_USE) == 960);
        }

        WHEN("it writes two registers of another card") {
            REQUIRE(desk.write(studio.sink, MAD_REG_GAIN_L, {low_gain, 0x42}) ==
                    MAD_RESULT_SUCCESS);

            THEN("the card has both, and they can be read back") {
                REQUIRE(reg_of(studio.nodes[1], MAD_REG_GAIN_L) == low_gain);
                REQUIRE(reg_of(studio.nodes[1], MAD_REG_GAIN_R) == 0x42);
                REQUIRE(desk.look_at(studio.sink, MAD_REG_GAIN_L) == low_gain);
            }
        }

        WHEN("it adds a route and enables the input") {
            REQUIRE(studio.nodes[2]->state().defaults_apply);
            REQUIRE(desk.route(studio.source, studio.sink, 2) ==
                    MAD_ROUTE_DONE);
            REQUIRE(desk.write(studio.sink, MAD_REG_INPUT_ENABLE, {2}) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(studio.settles(studio.nodes));

            THEN("every bridge has it, and the default setup is over") {
                for (const Node *node : studio.nodes) {
                    REQUIRE(node->state().route_count == 2);
                    REQUIRE_FALSE(node->state().defaults_apply);
                }
                REQUIRE(reg_of(studio.nodes[1], MAD_REG_INPUT_ENABLE) == 2);
                REQUIRE(studio.nodes[1]->card()->is_heard());
            }
        }

        WHEN("it asks for another rate") {
            const std::size_t before = desk.told();
            REQUIRE(desk.set_host(MAD_HOST_REG_RATE_REQUEST, 480) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(desk.host(MAD_HOST_REG_RATE_REQUEST) == 480);
            REQUIRE(studio.settles(studio.nodes));

            THEN("the cards use it, and the controller is told") {
                REQUIRE(reg_of(studio.nodes[0], MAD_REG_RATE) == 480);
                REQUIRE(reg_of(studio.nodes[1], MAD_REG_RATE) == 480);
                REQUIRE(studio.nodes[1]->card()->is_heard());
                REQUIRE(desk.count(before, MAD_EVENT_RATE_CHANGED,
                                   MAD_HOST_HANDLE, 480) == 1);
                REQUIRE(desk.count(before, MAD_EVENT_HOST_STATUS,
                                   MAD_HOST_HANDLE,
                                   MAD_HOST_STARTUP_COMPLETE) == 1);
            }
        }

        WHEN("a card that it watches changes") {
            const std::uint16_t watched = MAD_INT_CLOCK_LOCK;
            REQUIRE(desk.write(studio.sink, MAD_REG_INT_ENABLE, {watched}) ==
                    MAD_RESULT_SUCCESS);
            const std::size_t before = desk.told();
            REQUIRE(desk.set_host(MAD_HOST_REG_RATE_REQUEST, 480) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(studio.settles(studio.nodes));

            THEN("it is told about the interrupt") {
                REQUIRE(desk.count(before, MAD_EVENT_CARD_INTERRUPT,
                                   studio.sink, watched) >= 1);
            }
        }

        WHEN("a card is pulled out and put back") {
            const std::size_t before = desk.told();
            studio.nodes[0]->remove_card();
            studio.simulation.run_for(1s);
            REQUIRE(desk.count(before, MAD_EVENT_CARD_REMOVED, studio.source,
                               0) == 1);
            REQUIRE(desk.list_cards().size() == 2);
            studio.nodes[0]->insert_card({.id = first_card,
                                          .caps = MAD_CAP_AUDIO_SOURCE,
                                          .rates = two_rates,
                                          .input_count = 0});
            REQUIRE(studio.settles(studio.nodes));

            THEN("it is told about both, and nothing about a missing stream "
                 "(key test 17)") {
                REQUIRE(desk.count(before, MAD_EVENT_CARD_ADDED, studio.source,
                                   0) == 1);
                REQUIRE(desk.count(before, MAD_EVENT_CARD_FAULT, studio.sink,
                                   5) == 0);
            }
        }
    }

    GIVEN("the same on a network that loses frames") {
        Studio studio(2, {.lost_per_million = 100'000});

        WHEN("the controller turns the volume many times") {
            int failed = 0;
            for (std::uint16_t gain = 1; gain <= 200; ++gain) {
                failed += static_cast<int>(
                    studio.desk.write(studio.sink, MAD_REG_GAIN_L, {gain}) !=
                    MAD_RESULT_SUCCESS);
            }

            THEN("hardly any command fails, and the last volume stays") {
                // A command and its reply cross four cables, so a third of the
                // tries fail, and one command in 70 fails four times.
                CAPTURE(failed);
                REQUIRE(failed <= 10);
                REQUIRE(reg_of(studio.nodes[1], MAD_REG_GAIN_L) >= 199);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A controller on the coordinator's own bridge}
 * @WHEN{It disables a card}
 * @THEN{That ends the default setup, as it does from anywhere else}
 * @END_SCENARIO
 */
TEST_CASE("A controller may be on the coordinator's bridge") {
    GIVEN("a sink, and a controller with the lowest bridge ID") {
        System system(1, 3);
        Desk desk(system, *system.nodes[0]);
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));
        REQUIRE(mad_bridge_is_coordinator(&system.nodes[0]->bridge()));
        const std::uint16_t own = desk.host(MAD_HOST_REG_SELF_HANDLE);

        for (const bool is_own : {false, true}) {
            WHEN(std::string("it disables ") +
                 (is_own ? "itself" : "the sink")) {
                const Node &node = *system.nodes[is_own ? 0 : 1];
                const std::uint16_t card = is_own ? own : desk.list_cards()[1];
                REQUIRE((reg_of(&node, MAD_REG_CONTROL) & MAD_CONTROL_ENABLE) !=
                        0);
                REQUIRE(desk.write(card, MAD_REG_CONTROL, {0}) ==
                        MAD_RESULT_SUCCESS);
                REQUIRE(system.settles(system.nodes));

                THEN("the card stays disabled") {
                    REQUIRE((reg_of(&node, MAD_REG_CONTROL) &
                             MAD_CONTROL_ENABLE) == 0);
                    REQUIRE_FALSE(node.state().defaults_apply);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A sink that a controller has muted or turned down}
 * @WHEN{The card or its bridge restarts}
 * @THEN{It is never heard louder than before}
 * @END_SCENARIO
 */
TEST_CASE("A card that was turned down is never louder on the way back") {
    GIVEN("a source, a sink and a controller") {
        for (const bool is_muted : {false, true}) {
            for (const bool is_bridge : {false, true}) {
                CAPTURE(is_muted, is_bridge);
                Studio studio;
                Node &node = *studio.nodes[1];
                REQUIRE(studio.desk.write(studio.sink, MAD_REG_GAIN_L,
                                          {low_gain, low_gain}) ==
                        MAD_RESULT_SUCCESS);
                if (is_muted) {
                    REQUIRE(studio.desk.write(studio.sink, MAD_REG_MUTE, {1}) ==
                            MAD_RESULT_SUCCESS);
                }
                studio.simulation.run_for(1500ms);
                REQUIRE(node.card()->is_heard() == !is_muted);
                if (is_bridge) {
                    node.power_off();
                    node.power_on(2s);
                } else {
                    node.card()->restart();
                }
                const auto is_too_loud = [&] {
                    return node.card()->is_heard() &&
                           (is_muted ||
                            reg_of(&node, MAD_REG_GAIN_L) != low_gain ||
                            reg_of(&node, MAD_REG_GAIN_R) != low_gain);
                };
                REQUIRE(studio.wait_until(is_too_loud, 10s) > 10s);
                REQUIRE(node.card()->is_heard() == !is_muted);
            }
        }

        WHEN("the sink restarts, muted or not, by itself or with its bridge") {
            THEN("it was never too loud (key test 13 of the card contract)") {
                SUCCEED("checked for every case above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system that a controller has turned off}
 * @WHEN{One of the bridges restarts}
 * @THEN{The system turns on if that bridge's power was cut, and not otherwise}
 * @END_SCENARIO
 */
TEST_CASE("Cutting any bridge's power turns the system on") {
    for (const std::size_t index : {0U, 1U, 2U}) {
        GIVEN("a system that is off, and bridge " + std::to_string(index)) {
            Studio studio;
            REQUIRE(studio.desk.write(studio.sink, MAD_REG_GAIN_L,
                                      {low_gain}) == MAD_RESULT_SUCCESS);
            REQUIRE(studio.desk.set_host(MAD_HOST_REG_POWER_OFF, 1) ==
                    MAD_RESULT_SUCCESS);
            studio.simulation.run_for(2s);
            for (const Node *node : studio.nodes) {
                REQUIRE_FALSE(node->state().on);
                REQUIRE(node->bridge().card.phase == MAD_CARD_OFF);
                REQUIRE_FALSE(node->card()->read(MAD_REG_ID, 1));
            }
            Node &node = *studio.nodes[index];

            WHEN("its power is cut for a moment") {
                node.power_off();
                studio.simulation.run_for(100ms);
                node.power_on(1s);

                THEN("the whole system starts again (key test 14)") {
                    REQUIRE(studio.wait_until(
                                [&] { return studio.nodes[1]->state().on; },
                                10s) <= 10s);
                    REQUIRE(studio.starts_up(studio.nodes, 15s));
                    REQUIRE(studio.settles(studio.nodes));
                    REQUIRE(studio.nodes[1]->card()->is_heard());
                    REQUIRE(reg_of(studio.nodes[1], MAD_REG_GAIN_L) == 0x7FFF);
                    REQUIRE(studio.desk.list_cards().size() == 3);
                }
            }

            WHEN("it crashes") {
                node.crash();
                studio.simulation.run_for(20s);

                THEN("everything stays off") {
                    for (const Node *other : studio.nodes) {
                        REQUIRE_FALSE(other->state().on);
                        REQUIRE(other->bridge().card.phase == MAD_CARD_OFF);
                    }
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A controller whose bridge is unplugged}
 * @WHEN{It gives commands, and is plugged in again a minute later}
 * @THEN{Every command ends, and it is told what it has missed}
 * @END_SCENARIO
 */
TEST_CASE("A controller that is cut off is told what it missed") {
    GIVEN("two controllers, one of which is unplugged") {
        Studio studio;
        Desk &desk = studio.desk;
        Node &added = studio.add(40, studio.network);
        Desk other(studio, added);
        added.plug_in();
        REQUIRE(studio.settles(studio.nodes));
        const std::size_t before = desk.told();
        studio.nodes[2]->unplug();
        studio.simulation.run_for(5s);
        const std::uint16_t cut_off =
            MAD_HOST_STARTUP_COMPLETE | MAD_HOST_CUT_OFF;

        THEN("it is told, and only its own card still takes commands") {
            REQUIRE(desk.count(before, MAD_EVENT_HOST_STATUS, MAD_HOST_HANDLE,
                               cut_off) == 1);
            REQUIRE(desk.host(MAD_HOST_REG_STATUS) == cut_off);
            REQUIRE(desk.write(studio.own, MAD_REG_GAIN_L, {low_gain}) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(desk.write(studio.sink, MAD_REG_GAIN_L, {low_gain}) ==
                    MAD_RESULT_NO_ANSWER);
            REQUIRE(desk.set_host(MAD_HOST_REG_RATE_REQUEST, 480) ==
                    MAD_RESULT_NO_ANSWER);
            REQUIRE(desk.host(MAD_HOST_REG_RATE_REQUEST) == 0);
        }

        WHEN("much has changed when it returns") {
            REQUIRE(other.set_host(MAD_HOST_REG_RATE_REQUEST, 480) ==
                    MAD_RESULT_SUCCESS);
            studio.nodes[0]->remove_card();
            studio.simulation.run_for(60s);
            const std::size_t missed = desk.told();
            studio.nodes[2]->plug_in();
            REQUIRE(studio.settles(studio.nodes));

            THEN("it is told about everything (key test 16)") {
                REQUIRE(desk.count(missed, MAD_EVENT_RATE_CHANGED,
                                   MAD_HOST_HANDLE, 480) == 1);
                REQUIRE(desk.count(missed, MAD_EVENT_CARD_REMOVED,
                                   studio.source, 0) == 1);
                REQUIRE(desk.host(MAD_HOST_REG_STATUS) ==
                        MAD_HOST_STARTUP_COMPLETE);
                REQUIRE(desk.write(studio.sink, MAD_REG_GAIN_L, {low_gain}) ==
                        MAD_RESULT_SUCCESS);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system with a route and a volume that a controller has set}
 * @WHEN{One bridge is unplugged, the others start again, and it returns}
 * @THEN{The setup comes back if they lost their power, and not if they were
 * turned off and on}
 * @END_SCENARIO
 */
TEST_CASE("A setup is forgotten when the system is turned off and on") {
    for (const bool is_command : {false, true}) {
        GIVEN(std::string("a chosen setup, and bridges that ") +
              (is_command ? "are turned off and on" : "lose their power")) {
            Studio studio;
            Desk &desk = studio.desk;
            REQUIRE(desk.route(studio.source, studio.sink, 2) ==
                    MAD_ROUTE_DONE);
            REQUIRE(desk.write(studio.sink, MAD_REG_GAIN_L, {low_gain}) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(studio.settles(studio.nodes));
            Node &kept = *studio.nodes[0];
            const std::vector<Node *> others{studio.nodes[1], studio.nodes[2]};
            kept.unplug();
            studio.simulation.run_for(5s);
            if (is_command) {
                REQUIRE(desk.set_host(MAD_HOST_REG_POWER_OFF, 1) ==
                        MAD_RESULT_SUCCESS);
                studio.simulation.run_for(2s);
                studio.nodes[1]->power_off();
                studio.nodes[1]->power_on(100ms);
            } else {
                for (Node *node : others) {
                    node->power_off();
                }
                for (Node *node : others) {
                    node->power_on(100ms);
                }
            }
            studio.simulation.run_for(1s);
            REQUIRE(studio.wait_until([&] { return others[1]->state().on; },
                                      10s) <= 10s);
            REQUIRE(studio.starts_up(others, 20s));
            REQUIRE(others[0]->state().route_count == 0);
            REQUIRE(reg_of(others[0], MAD_REG_GAIN_L) == 0x7FFF);

            WHEN("the other bridge returns") {
                kept.plug_in();
                REQUIRE(studio.settles(studio.nodes));
                studio.simulation.run_for(1s);

                THEN("the setup is there or not, as it should be "
                     "(key test 18)") {
                    REQUIRE(kept.state().route_count == (is_command ? 1 : 2));
                    REQUIRE(kept.state().defaults_apply == is_command);
                    REQUIRE(reg_of(others[0], MAD_REG_GAIN_L) ==
                            (is_command ? 0x7FFF : low_gain));
                }
            }
        }
    }
}

namespace {

/**
 * Has a controller do something at random.
 *
 * @param studio The system.
 * @param random The source of chance.
 */
void do_something(Studio &studio, Random &random) {
    const auto pick = [&](std::uint64_t limit) {
        return static_cast<std::uint16_t>(random.below(limit));
    };
    const std::vector<std::uint16_t> handles = studio.desk.list_cards();
    const std::uint16_t card =
        handles.empty() ? std::uint16_t{0x0999} : handles[pick(handles.size())];
    switch (pick(5)) {
    case 0:
        studio.desk.write(card, MAD_REG_GAIN_L, {pick(0x8000), pick(0x8000)});
        break;
    case 1:
        studio.desk.write(card, MAD_REG_CONTROL, {pick(4)});
        break;
    case 2:
        studio.desk.set_host(MAD_HOST_REG_RATE_REQUEST,
                             pick(2) == 0 ? std::uint16_t{0}
                                          : std::uint16_t{480});
        break;
    case 3:
        studio.desk.write(MAD_HOST_HANDLE, MAD_HOST_REG_ROUTE_DEST,
                          {card, static_cast<std::uint16_t>(1 + pick(2)),
                           pick(2) == 0 ? std::uint16_t{0} : studio.source, 1});
        break;
    default:
        studio.desk.write(card, MAD_REG_INT_ENABLE, {pick(0x100)});
        break;
    }
}

/**
 * Does something to a bridge at random. The controller's own bridge never
 * loses its power, so that its card does not restart.
 *
 * @param studio The system.
 * @param random The source of chance.
 */
void disturb(Studio &studio, Random &random) {
    const std::uint64_t index = random.below(std::uint64_t{3});
    Node &node = *studio.nodes[index];
    switch (random.below(std::uint64_t{6})) {
    case 0:
        node.unplug();
        break;
    case 1:
        if (index != 2) {
            node.power_off();
            node.power_on(random.below(Duration(3s)));
        }
        break;
    case 2:
        if (index != 2) {
            node.card()->restart();
        }
        break;
    default:
        node.plug_in();
        break;
    }
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Systems on bad cables, with many different seeds}
 * @WHEN{Bridges come and go for a while, and a controller changes things}
 * @THEN{Every command ends, and the events have told the controller exactly
 * what the Host registers say}
 * @END_SCENARIO
 */
TEST_CASE("What a controller is told always adds up") {
    GIVEN("systems on bad cables, with many different seeds") {
        for (std::uint64_t seed = 0; seed < 20; ++seed) {
            CAPTURE(seed);
            Studio studio(seed, {.lost_per_million = 10'000});
            Desk &desk = studio.desk;
            std::vector<std::uint16_t> known = desk.list_cards();
            std::uint16_t rate = desk.host(MAD_HOST_REG_RATE_IN_USE);
            std::uint16_t status = desk.host(MAD_HOST_REG_STATUS);
            const std::size_t before = desk.told();

            Random random(seed);
            for (int i = 0; i < 40; ++i) {
                disturb(studio, random);
                do_something(studio, random);
                studio.simulation.run_for(random.below(Duration(1s)));
            }
            studio.plug_in();
            REQUIRE(studio.settles(studio.nodes, 30s));

            const std::vector<MailboxEvent> &events =
                studio.nodes[2]->card()->mailbox().events();
            for (std::size_t i = before; i < events.size(); ++i) {
                const MailboxEvent &event = events[i];
                if (event.type == MAD_EVENT_CARD_REMOVED) {
                    REQUIRE(std::erase(known, event.card) == 1);
                } else if (event.type == MAD_EVENT_CARD_ADDED) {
                    std::erase(known, event.card);
                    known.push_back(event.card);
                } else if (event.type == MAD_EVENT_RATE_CHANGED) {
                    rate = event.flags;
                } else if (event.type == MAD_EVENT_HOST_STATUS) {
                    status = event.flags;
                }
            }
            std::ranges::sort(known);
            std::vector<std::uint16_t> listed = desk.list_cards();
            std::ranges::sort(listed);
            REQUIRE(known == listed);
            REQUIRE(rate == desk.host(MAD_HOST_REG_RATE_IN_USE));
            REQUIRE(status == desk.host(MAD_HOST_REG_STATUS));
        }

        WHEN("each has been through some trouble") {
            THEN("the controller of each knows what is there") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Systems on bad cables, with many different seeds}
 * @WHEN{Bridges restart in every way, and a controller turns the system off now
 * and then}
 * @THEN{Cutting one bridge's power brings everything back}
 * @END_SCENARIO
 */
TEST_CASE("A system that is turned off at random can be turned on") {
    GIVEN("systems on bad cables, with many different seeds") {
        int off_count = 0;
        for (std::uint64_t seed = 0; seed < 20; ++seed) {
            CAPTURE(seed);
            Studio studio(seed, {.lost_per_million = 10'000});
            Random random(seed);
            for (int i = 0; i < 40; ++i) {
                Node &node = *studio.nodes[random.below(std::uint64_t{3})];
                switch (random.below(std::uint64_t{8})) {
                case 0:
                    node.unplug();
                    break;
                case 1:
                    node.power_off();
                    node.power_on(random.below(Duration(3s)));
                    break;
                case 2:
                    node.crash();
                    break;
                case 3:
                    studio.nodes[2]->card()->give_command(
                        {.target = MAD_HOST_HANDLE,
                         .address = MAD_HOST_REG_POWER_OFF,
                         .values = {1}});
                    break;
                default:
                    node.plug_in();
                    break;
                }
                studio.simulation.run_for(random.below(Duration(3s)));
            }
            studio.plug_in();
            REQUIRE(studio.settles(studio.nodes, 30s));
            off_count += static_cast<int>(!studio.nodes[0]->state().on);

            Node &last = *studio.nodes[seed % 3];
            last.power_off();
            last.power_on();
            REQUIRE(studio.wait_until([&] { return last.state().on; }, 10s) <=
                    10s);
            REQUIRE(studio.starts_up(studio.nodes, 30s));
            REQUIRE(studio.settles(studio.nodes, 30s));
            for (const Node *node : studio.nodes) {
                REQUIRE(node->bridge().card.phase == MAD_CARD_RUNNING);
            }
            REQUIRE(studio.desk.list_cards().size() == 3);
            REQUIRE(studio.desk.write(studio.desk.list_cards()[1],
                                      MAD_REG_GAIN_L,
                                      {low_gain}) == MAD_RESULT_SUCCESS);
        }
        CAPTURE(off_count);
        REQUIRE(off_count > 0);

        WHEN("the power of one bridge in each has been cut") {
            THEN("each is on, and works") {
                SUCCEED("checked for every seed above");
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
