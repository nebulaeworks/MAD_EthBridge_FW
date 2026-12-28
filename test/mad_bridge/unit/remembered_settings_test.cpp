/**
 * @file
 * @test
 * What a bridge remembers about other bridges' cards, and what it does about
 * its own.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_remembered_settings Remembered settings
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of every card here. */
constexpr std::uint16_t card_id = 0x0042;

/**
 * Settings that can be recognised.
 *
 * @param mark A value to recognise them by.
 * @return The settings.
 */
mad_card_settings make_settings(std::uint16_t mark) {
    mad_card_settings settings{};
    settings.enable = 1;
    settings.gain_left = mark;
    return settings;
}

/**
 * Delivers a BRIDGE message from a bridge that knows its card's settings.
 *
 * @param bench The bridge under test.
 * @param from Who sends it.
 * @param follows Which coordinator it follows.
 * @param mark The settings, by the value to recognise them by.
 * @param lost Whether it says that they are lost instead.
 */
void hear_settings(Bench &bench, mad_bridge_id from, mad_bridge_id follows,
                   std::uint16_t mark, bool lost = false) {
    mad_bridge_message message{};
    message.sender = {from, true, true, false, false};
    message.follows = follows;
    message.settings_lost = lost;
    message.card.id = card_id;
    message.card.contract = MAD_VERSION_CODE(2, 0, 0);
    message.abilities.capacity = MAD_CAPACITY;
    message.settings = make_settings(mark);
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    bench.deliver(frame);
}

/**
 * Delivers a whole GET_STATE reply with settings for every card.
 *
 * @param bench The bridge under test.
 * @param state The state.
 * @param request_id Which request it replies to.
 * @param mark The settings, by the value to recognise them by.
 */
void send_reply(Bench &bench, const mad_state &state, std::uint16_t request_id,
                std::uint16_t mark) {
    const mad_card_settings settings = make_settings(mark);
    mad_settings_list list{};
    for (std::size_t i = 0; i < state.card_count; ++i) {
        list.of_card[i] = &settings;
    }
    const mad_state_envelope envelope{state.version.coordinator, own_id,
                                      request_id};
    const std::uint8_t parts = mad_state_part_count(&state, &list);
    for (std::uint8_t part = 0; part < parts; ++part) {
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_state_frame(&state, &list, part, &envelope,
                                           frame.data()));
        bench.deliver(frame);
    }
}

/**
 * The settings that a bridge remembers for another one's card.
 *
 * @param bench The bridge under test.
 * @param id The other bridge.
 * @return The value to recognise them by, or 0 if it remembers none.
 */
std::uint16_t remembered(const Bench &bench, mad_bridge_id id) {
    const mad_remembered_settings &remembered =
        bench.bridge->remembered_settings;
    for (std::size_t i = 0; i < remembered.count; ++i) {
        if (mad_bridge_id_compare(remembered.cards[i].bridge, id) == 0) {
            return remembered.cards[i].settings.gain_left;
        }
    }
    return 0;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows a coordinator}
 * @WHEN{It hears about the settings of other cards}
 * @THEN{It remembers what a card's own bridge says rather than what a reply
 * says, and only from bridges that follow the same coordinator}
 * @END_SCENARIO
 */
TEST_CASE("A bridge remembers the settings of other cards") {
    GIVEN("a bridge that follows a coordinator, whose state lists two cards") {
        Bench bench;
        constexpr mad_bridge_id third_id{{0x02, 0, 0, 0, 0, 3}};
        const auto state = make_state({5, 1, old_id}, 111);
        add_card(*state, peer_id, card_id);
        add_card(*state, third_id, card_id);
        bench.hear_coordinator(*state);

        WHEN("it has just started") {
            bench.run_for(111 * ms);
            const auto asked = bench.requests();
            REQUIRE(asked.size() == 1);
            hear_settings(bench, third_id, old_id, 0x30);
            send_reply(bench, *state, request_id(asked[0]), 0x99);

            THEN("it asks once, though it has the state already") {
                for (int i = 0; i < 10; ++i) {
                    bench.hear_announcement(*state);
                    bench.run_for(250 * ms);
                }
                REQUIRE(bench.requests().size() == 1);
            }

            THEN("the reply counts only for cards that have not been heard") {
                REQUIRE(remembered(bench, peer_id) == 0x99);
                REQUIRE(remembered(bench, third_id) == 0x30);
                hear_settings(bench, peer_id, old_id, 0x20);
                REQUIRE(remembered(bench, peer_id) == 0x20);
            }

            THEN("lost settings and those of other systems change nothing") {
                hear_settings(bench, third_id, old_id, 0x31, true);
                hear_settings(bench, peer_id, peer_id, 0x21);
                hear_settings(bench, peer_id, {}, 0x22);
                REQUIRE(remembered(bench, third_id) == 0x30);
                REQUIRE(remembered(bench, peer_id) == 0x99);
            }
        }

        WHEN("another bridge asks it for the state") {
            hear_settings(bench, third_id, old_id, 0x30);
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(mad_write_get_state_frame(peer_id, own_id, 0x0707,
                                                   frame.data()));
            bench.sent.clear();
            bench.deliver(frame);

            THEN("the reply has the settings that it knows") {
                REQUIRE(bench.sent.size() == 1);
                mad_state_part part{};
                REQUIRE(mad_read_state_part(bench.sent[0].data() + 22,
                                            bench.sent[0].size() - 22, &part));
                mad_handle handle{};
                mad_card_settings settings{};
                REQUIRE(mad_read_state_settings(part.data, part.size, 0,
                                                &handle, &settings));
                REQUIRE(handle.value == state->cards[1].handle.value);
                REQUIRE(settings.gain_left == 0x30);
                REQUIRE_FALSE(mad_read_state_settings(part.data, part.size, 1,
                                                      &handle, &settings));
            }
        }

        WHEN("it hears of more cards than it has room for") {
            hear_settings(bench, third_id, old_id, 0x30);
            for (std::uint16_t i = 0; i < MAD_CARDS_MAX + 5; ++i) {
                const auto high = static_cast<std::uint8_t>(1 + i / 256);
                const auto low = static_cast<std::uint8_t>(i % 256);
                // An unlisted peer makes room for the next one once it is gone.
                hear_settings(bench, {{0x02, 0, 0, 0, high, low}}, old_id,
                              0x40);
                bench.hear_announcement(*state);
                bench.run_for(250 * ms);
            }

            THEN("it forgets one that is not listed first") {
                REQUIRE(bench.bridge->remembered_settings.count ==
                        MAD_CARDS_MAX);
                REQUIRE(remembered(bench, third_id) == 0x30);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that has restarted}
 * @WHEN{Its coordinator sends it a state that a user has chosen}
 * @THEN{It asks for the settings right away}
 * @END_SCENARIO
 */
TEST_CASE("A restarted bridge asks for the settings of a chosen state") {
    GIVEN("a bridge that holds nothing") {
        Bench bench;

        WHEN("its coordinator sends it a chosen state") {
            const auto state = make_state({5, 1, old_id}, 111);
            state->is_chosen = true;
            add_card(*state, own_id, card_id);
            bench.hear_coordinator(*state);
            bench.run_for(200 * ms);

            THEN("it asks for the settings right away") {
                REQUIRE_FALSE(bench.requests().empty());
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card is enabled}
 * @WHEN{It joins a system that does not list the card}
 * @THEN{The bridge leaves the card's settings to the coordinator}
 * @END_SCENARIO
 */
TEST_CASE("A card keeps its settings when it joins another system") {
    GIVEN("a bridge whose card is enabled") {
        Bench bench;
        mad_bridge_set_card_present(bench.bridge.get(), {bench.now}, true);
        std::array<std::uint16_t, MAD_COMMON_REGISTERS> registers{};
        registers[MAD_REG_ID / 2] = card_id;
        registers[MAD_REG_STATUS / 2] = MAD_STATUS_READY;
        registers[MAD_REG_CONTROL / 2] = MAD_CONTROL_MUTE;
        registers[MAD_REG_CONTRACT / 2] = MAD_VERSION_CODE(2, 0, 0);
        bench.run_for(50 * ms);
        mad_bridge_card_done(bench.bridge.get(), {bench.now}, true,
                             registers.data());
        const auto state = make_state({5, 1, old_id}, 111);
        add_card(*state, own_id, card_id);
        bench.hear_coordinator(*state);
        bench.run_for(111 * ms);
        send_reply(bench, *state, request_id(bench.requests().at(0)), 0x99);
        const mad_card &card = bench.bridge->card;
        REQUIRE(card.own.values.gain_left == 0x99);
        REQUIRE_FALSE(card.own.untouched);

        WHEN("its coordinator's next state lists it too") {
            const auto next = make_state({5, 2, old_id}, 222);
            add_card(*next, own_id, card_id);
            bench.hear_coordinator(*next);

            THEN("nothing happens to it") {
                REQUIRE(card.phase == MAD_CARD_RUNNING);
                REQUIRE(card.own.values.gain_left == 0x99);
            }
        }

        WHEN("it holds a state from its coordinator that does not list it") {
            bench.hear_coordinator(*make_state({5, 2, old_id}, 222));

            THEN("it keeps its settings, and its coordinator disables it") {
                REQUIRE(card.phase == MAD_CARD_RUNNING);
                REQUIRE(card.own.values.gain_left == 0x99);
            }
        }
    }
}

namespace {

/**
 * Delivers a BRIDGE message from a bridge that comes from a lesser system, in
 * which its card was disabled, and now follows the bridge under test.
 *
 * @param bench The bridge under test.
 * @param id The card's ID.
 * @param is_untouched Whether nobody has changed the card's volume.
 * @param is_enabled Whether the card was enabled after all.
 * @param held Which state the bridge holds.
 */
void hear_arrival(Bench &bench, std::uint16_t id, bool is_untouched,
                  bool is_enabled = false,
                  mad_state_version held = {1, 1, peer_id}) {
    mad_bridge_message message{};
    message.sender = {peer_id, true, true, false, false};
    message.follows = own_id;
    message.held = held;
    message.settings_untouched = is_untouched;
    message.card.id = id;
    message.card.contract = MAD_VERSION_CODE(2, 0, 0);
    message.status = MAD_STATUS_READY;
    message.abilities.capacity = MAD_CAPACITY;
    message.settings.enable = is_enabled ? 1 : 0;
    message.settings.gain_left = 0x7F;
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    bench.deliver(frame);
}

/**
 * Carries out every command from the bridge under test for a while.
 *
 * @param bench The bridge under test.
 * @return The commands, in order.
 */
std::vector<mad_command> obey(Bench &bench) {
    std::vector<mad_command> obeyed;
    for (int i = 0; i < 1000; ++i) {
        const auto sent = commands_from(bench, MAD_FRAME_REQUEST);
        bench.sent.clear();
        for (const Frame &frame : sent) {
            mad_command command{};
            REQUIRE(mad_read_command(frame.data() + 22, frame.size() - 22,
                                     &command));
            obeyed.push_back(command);
            const mad_command_reply done{};
            Frame reply(MAD_CONTROL_FRAME_MAX);
            reply.resize(mad_write_command_reply_frame(
                &done, peer_id, own_id, request_id(frame), reply.data()));
            bench.deliver(reply);
        }
        bench.run_for(1 * ms);
    }
    return obeyed;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a chosen state, which remembers a card's settings}
 * @WHEN{The card's bridge returns with a state that nobody chose}
 * @THEN{The card is given back its settings, apart from any that someone has
 * changed since, and enabled last}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator gives back the settings of a chosen state") {
    GIVEN("a coordinator that took over a chosen state") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        state->is_chosen = true;
        add_card(*state, peer_id, card_id);
        // What it remembers does not change in the first second.
        for (int i = 0; i < 8; ++i) {
            bench.hear_coordinator(*state);
            bench.run_for(250 * ms);
        }
        hear_settings(bench, peer_id, old_id, 0x20);
        REQUIRE(remembered(bench, peer_id) == 0x20);
        bench.run_for(505 * ms);
        for (int i = 0; !mad_bridge_is_coordinator(bench.bridge.get()); ++i) {
            REQUIRE(i < 2000);
            hear_settings(bench, peer_id, old_id, 0x20);
            bench.run_for(1 * ms);
        }
        bench.run_for(500 * ms);
        REQUIRE(bench.held().is_chosen);
        bench.sent.clear();

        WHEN("the card returns untouched") {
            hear_arrival(bench, card_id, true);
            const auto commands = obey(bench);

            THEN("it gets its volume, and is then enabled") {
                REQUIRE(commands.size() == 2);
                REQUIRE(commands[0].address == MAD_REG_GAIN_L);
                REQUIRE(commands[0].count == 3);
                REQUIRE(commands[0].values[0] == 0x20);
                REQUIRE(commands[1].address == MAD_REG_CONTROL);
                REQUIRE(commands[1].count == 1);
                REQUIRE(commands[1].values[0] == 1);
            }
        }

        WHEN("its bridge holds a state from before this one restarted") {
            mad_state_version before = bench.held().version;
            ++before.session;
            hear_arrival(bench, card_id, true, false, before);
            const auto commands = obey(bench);

            THEN("that does not pass for the chosen one") {
                REQUIRE(commands.size() == 2);
                REQUIRE(commands[0].values[0] == 0x20);
                REQUIRE(commands[1].values[0] == 1);
            }
        }

        WHEN("someone has changed its volume") {
            hear_arrival(bench, card_id, false);
            const auto commands = obey(bench);

            THEN("it is enabled, and keeps that volume") {
                REQUIRE(commands.size() == 1);
                REQUIRE(commands[0].address == MAD_REG_CONTROL);
                REQUIRE(commands[0].values[0] == 1);
                REQUIRE(remembered(bench, peer_id) == 0x20);
            }
        }

        WHEN("its bridge says that it is touched after the first command") {
            hear_arrival(bench, card_id, true);
            for (int i = 0; commands_from(bench, MAD_FRAME_REQUEST).empty();
                 ++i) {
                REQUIRE(i < 1000);
                bench.run_for(1 * ms);
            }
            hear_arrival(bench, card_id, false);

            THEN("it still gets everything") {
                const auto commands = obey(bench);
                REQUIRE(commands.size() == 2);
                REQUIRE(commands[0].values[0] == 0x20);
                REQUIRE(commands[1].values[0] == 1);
            }
        }

        WHEN("another card returns in its place") {
            hear_arrival(bench, card_id + 1, true);

            THEN("it gets nothing") {
                REQUIRE(obey(bench).empty());
                REQUIRE(remembered(bench, peer_id) == 0x7F);
            }
        }

        WHEN("another card returns in its place, already enabled") {
            hear_arrival(bench, card_id + 1, true, true);
            const auto commands = obey(bench);

            THEN("it is disabled, as the default setup is not in charge") {
                REQUIRE(commands.size() == 1);
                REQUIRE(commands[0].address == MAD_REG_CONTROL);
                REQUIRE(commands[0].count == 1);
                REQUIRE(commands[0].values[0] == 0);
                REQUIRE(remembered(bench, peer_id) == 0x7F);
            }
        }
    }
}

namespace {

/** A bridge whose card is remembered, besides the one of peer_id. */
constexpr mad_bridge_id other_id{{0x02, 0, 0, 0, 0, 3}};

/**
 * A coordinator that holds a chosen state, with a list of peers that it has
 * heard. It is put together by hand, so that an entry of the list can be
 * given to another bridge.
 */
struct Meeting {
    /** What it remembers. */
    mad_remembered_settings remembered{};

    /** The peers. */
    mad_peers peers{};

    /** The state that it holds. */
    std::unique_ptr<mad_state> held = make_state({5, 1, old_id}, 111);

    /** Its own card. */
    mad_card card{};

    /**
     * Makes a peer that comes from a lesser state and follows the
     * coordinator.
     *
     * @param id The peer's bridge.
     * @param since When it was last heard after it had been gone.
     * @return The peer.
     */
    static mad_peer make_peer(mad_bridge_id id, mad_instant since) {
        mad_peer peer{};
        peer.id = id;
        peer.present = true;
        peer.version = MAD_PROTOCOL_VERSION;
        peer.described = true;
        peer.present_since = since;
        peer.message.sender = {id, true, true, false, false};
        peer.message.follows = own_id;
        peer.message.held = {1, 1, id};
        peer.message.settings_untouched = true;
        peer.message.card.id = card_id;
        peer.message.card.contract = MAD_VERSION_CODE(2, 0, 0);
        peer.message.settings = make_settings(0x7F);
        return peer;
    }

    /**
     * Lets what is remembered hear what a peer says.
     *
     * @param index The peer's place in the list.
     */
    void hear(std::size_t index) {
        held->is_chosen = true;
        const mad_remembered_settings_world world{own_id, &card, held.get(),
                                                  MAD_KIND_CHOSEN, true};
        mad_remembered_settings_hear(&remembered, &world, &peers,
                                     &peers.list[index], own_id);
    }

    /**
     * Whether the card of a bridge is to be given back what is remembered.
     *
     * @param id The bridge.
     * @return Whether it is.
     */
    bool is_due(mad_bridge_id id) const {
        return mad_remembered_settings_find_gift(&remembered, id, card_id) !=
               nullptr;
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator that remembers a card and has compared its bridge}
 * @WHEN{The bridge has gone and returns from a lesser state}
 * @THEN{It is compared again, and the card is given back its settings}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator compares a bridge again after it has been gone") {
    GIVEN("a coordinator that has given a card back its settings") {
        Meeting meeting;
        meeting.peers.count = 1;
        meeting.peers.list[0] = Meeting::make_peer(peer_id, {1 * second});
        meeting.hear(0);
        mad_remembered_settings_begin_to_follow(&meeting.remembered);
        meeting.hear(0);
        REQUIRE(meeting.is_due(peer_id));
        mad_remembered_settings_given(&meeting.remembered, peer_id);

        WHEN("the same bridge says the same again") {
            meeting.hear(0);

            THEN("it is not compared again") {
                REQUIRE_FALSE(meeting.is_due(peer_id));
            }
        }

        WHEN("it has been gone, and is heard again") {
            meeting.peers.list[0].present_since = {6 * second};
            meeting.hear(0);

            THEN("its card is given back its settings once more") {
                REQUIRE(meeting.is_due(peer_id));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator that has compared one bridge, and remembers the card of
 * another}
 * @WHEN{The other bridge takes the place of the first in the list of peers}
 * @THEN{It is compared as if it were new, and does not inherit the result}
 * @END_SCENARIO
 */
TEST_CASE("A bridge does not inherit what was compared for another") {
    GIVEN("a coordinator that has compared the bridge in the first place") {
        Meeting meeting;
        meeting.peers.count = 2;
        meeting.peers.list[0] = Meeting::make_peer(peer_id, {1 * second});
        meeting.peers.list[1] = Meeting::make_peer(other_id, {1 * second});
        meeting.hear(0);
        meeting.hear(1);
        mad_remembered_settings_begin_to_follow(&meeting.remembered);
        meeting.hear(0);
        REQUIRE(meeting.is_due(peer_id));

        WHEN("another bridge takes its place") {
            meeting.peers.list[0] = Meeting::make_peer(other_id, {1 * second});
            meeting.hear(0);

            THEN("its card is given back its settings") {
                REQUIRE(meeting.is_due(other_id));
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
