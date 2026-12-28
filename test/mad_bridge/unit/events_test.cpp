/**
 * @file
 * @test
 * Which events a bridge gives to its own controller, and how it tells other
 * bridges about its card's interrupts.
 */

#include <array>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "panel.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_events Events
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** Events, as Bench::events holds them. */
using Events = std::vector<std::array<std::uint16_t, 3>>;

/**
 * The EVENT frames that a bridge has sent.
 *
 * @param bench The bridge under test.
 * @param type Whether to look for requests or replies.
 * @return Their frames, in order.
 */
std::vector<Frame> event_frames(const Bench &bench, mad_frame_type type) {
    std::vector<Frame> found;
    for (const Frame &frame : bench.sent) {
        if (frame[15] == type && frame[16] == MAD_MESSAGE_EVENT) {
            found.push_back(frame);
        }
    }
    return found;
}

/**
 * Delivers an EVENT message.
 *
 * @param bench The bridge under test.
 * @param event The event.
 * @param id Its REQUEST_ID.
 */
void send_event(Bench &bench, const mad_card_event &event, std::uint16_t id) {
    Frame frame(MAD_CONTROL_FRAME_MAX);
    frame.resize(
        mad_write_event_frame(&event, peer_id, own_id, id, frame.data()));
    bench.deliver(frame);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A controller that has read what is there}
 * @WHEN{The shared state changes}
 * @THEN{The controller is told about each difference, removed cards first}
 * @END_SCENARIO
 */
TEST_CASE("A controller is told what has changed") {
    GIVEN("a controller that has started before another card is READY") {
        Panel panel;
        panel.bench.events.clear();

        WHEN("that card becomes READY") {
            panel.state->cards[1].ready = true;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told") {
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_CARD_ADDED, peer_handle, 0}});
            }
        }
    }

    GIVEN("a controller that knows one other card") {
        Panel panel;
        panel.state->cards[0].ready = true;
        panel.state->cards[1].ready = true;
        panel.publish();
        panel.run_for(5 * ms);
        panel.bench.events.clear();
        mad_state &state = *panel.state;

        WHEN("nothing changes that it has to know") {
            state.network_time_us = 77;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told nothing") { REQUIRE(panel.bench.events.empty()); }
        }

        WHEN("a card is replaced by another one") {
            state.cards[1].present = false;
            add_card(state, {{0x02, 0, 0, 0, 0, 3}}, 0x0043);
            state.cards[2].ready = true;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told of the old one first") {
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_CARD_REMOVED, peer_handle, 0},
                               {MAD_EVENT_CARD_ADDED, 0x0703, 0}});
            }
        }

        WHEN("two cards swap their handles") {
            std::swap(state.cards[0].handle, state.cards[1].handle);
            panel.publish();
            panel.run_for(5 * ms);

            THEN("both are removed before either is added") {
                REQUIRE(panel.bench.events.size() == 4);
                REQUIRE(panel.bench.events[0][0] == MAD_EVENT_CARD_REMOVED);
                REQUIRE(panel.bench.events[1][0] == MAD_EVENT_CARD_REMOVED);
                REQUIRE(panel.bench.events[2][0] == MAD_EVENT_CARD_ADDED);
                REQUIRE(panel.bench.events[3][0] == MAD_EVENT_CARD_ADDED);
            }
        }

        WHEN("a card restarts") {
            ++state.cards[1].restarts;
            state.cards[1].ready = false;
            panel.publish();
            panel.run_for(5 * ms);
            const Events before = panel.bench.events;
            state.cards[1].ready = true;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told once the card is READY again") {
                REQUIRE(before.empty());
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_CARD_ADDED, peer_handle, 0}});
            }
        }

        WHEN("a card has two faults, and then one, and then none") {
            state.cards[1].faults = 1U << 3U | 1U << 5U;
            panel.publish();
            panel.run_for(5 * ms);
            state.cards[1].faults = 1U << 5U;
            panel.publish();
            panel.run_for(5 * ms);
            state.cards[1].faults = 0;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told of each fault, and that all are over") {
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_CARD_FAULT, peer_handle, 3},
                               {MAD_EVENT_CARD_FAULT, peer_handle, 5},
                               {MAD_EVENT_CARD_FAULT, peer_handle, 0}});
            }
        }

        WHEN("the rate and HOST_STATUS change") {
            state.rate = 960;
            state.host_status |= MAD_HOST_RATE_CHANGING;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told the new values") {
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_RATE_CHANGED, MAD_HOST_HANDLE, 960},
                               {MAD_EVENT_HOST_STATUS, MAD_HOST_HANDLE,
                                state.host_status}});
            }
        }

        WHEN("another card in the same slot has the same handle") {
            state.cards[1].card.id = 0x0043;
            panel.publish();
            panel.run_for(5 * ms);

            THEN("it is told that the old one is gone") {
                REQUIRE(panel.bench.events ==
                        Events{{MAD_EVENT_CARD_REMOVED, peer_handle, 0},
                               {MAD_EVENT_CARD_ADDED, peer_handle, 0}});
            }
        }

        WHEN("a coordinator lists the same handle twice") {
            add_card(state, {{0x02, 0, 0, 0, 0, 3}}, 0x0043);
            state.cards[2].ready = true;
            state.cards[2].handle.value = peer_handle;
            state.cards[2].faults = 1U << 3U;
            panel.publish();
            panel.run_for(100 * ms);

            THEN("it is not told the same things for ever") {
                REQUIRE(panel.bench.events.size() < 3);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card raises interrupts}
 * @WHEN{There are controllers on this bridge and on another}
 * @THEN{All of them are told, except about mailboxes}
 * @END_SCENARIO
 */
TEST_CASE("Interrupts reach every controller") {
    GIVEN("a controller, and another one on another bridge") {
        Panel panel;
        Bench &bench = panel.bench;
        mad_bridge_message message{};
        message.sender = {peer_id, true, true, false, false};
        message.follows = old_id;
        message.card.id = 0x0042;
        message.card.contract = MAD_VERSION_CODE(2, 0, 0);
        message.card.caps = MAD_CAP_HID;
        message.status = MAD_STATUS_READY;
        message.abilities.capacity = MAD_CAPACITY;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        bench.deliver(frame);
        panel.run_for(5 * ms);
        bench.events.clear();
        bench.sent.clear();

        WHEN("its card raises an error and shows a command") {
            bench.raise(MAD_INT_ERROR | MAD_INT_MAILBOX);
            panel.run_for(5 * ms);

            THEN("both controllers are told about the error only") {
                REQUIRE(bench.events == Events{{MAD_EVENT_CARD_INTERRUPT,
                                                own_handle, MAD_INT_ERROR}});
                const auto sent = event_frames(bench, MAD_FRAME_REQUEST);
                REQUIRE(sent.size() == 1);
                REQUIRE(sent[0][5] == peer_id.bytes[5]);
                mad_card_event event;
                REQUIRE(mad_read_event(sent[0].data() +
                                           MAD_ETHERNET_HEADER_SIZE +
                                           MAD_CONTROL_HEADER_SIZE,
                                       4, &event));
                REQUIRE(event.card.value == own_handle);
                REQUIRE(event.flags == MAD_INT_ERROR);
            }

            THEN("the message is repeated until there is a reply") {
                panel.run_for(20 * ms);
                const auto sent = event_frames(bench, MAD_FRAME_REQUEST);
                REQUIRE(sent.size() == 2);
                REQUIRE(request_id(sent[0]) == request_id(sent[1]));
                Frame reply(MAD_CONTROL_FRAME_MAX);
                reply.resize(mad_write_event_reply_frame(
                    peer_id, own_id, request_id(sent[0]), reply.data()));
                bench.deliver(reply);
                panel.run_for(200 * ms);
                REQUIRE(event_frames(bench, MAD_FRAME_REQUEST).size() == 2);
            }

            THEN("the bridge gives up after four tries") {
                panel.run_for(300 * ms);
                REQUIRE(event_frames(bench, MAD_FRAME_REQUEST).size() == 4);
            }

            THEN("losing the link drops the message, and those that wait") {
                bench.raise(MAD_INT_READY);
                panel.run_for(1 * ms);
                mad_bridge_set_link(bench.bridge.get(), {bench.now}, false);
                mad_bridge_set_link(bench.bridge.get(), {bench.now}, true);
                panel.run_for(300 * ms);
                REQUIRE(event_frames(bench, MAD_FRAME_REQUEST).size() == 1);
            }

            THEN("more interrupts wait for their turn, in one message") {
                bench.raise(MAD_INT_READY);
                panel.run_for(1 * ms);
                bench.raise(MAD_INT_ERROR);
                panel.run_for(1 * ms);
                REQUIRE(event_frames(bench, MAD_FRAME_REQUEST).size() == 1);
                panel.run_for(100 * ms);
                const auto sent = event_frames(bench, MAD_FRAME_REQUEST);
                REQUIRE(sent.size() >= 5);
                REQUIRE(sent[4].at(MAD_ETHERNET_HEADER_SIZE +
                                   MAD_CONTROL_HEADER_SIZE + 3) ==
                        (MAD_INT_READY | MAD_INT_ERROR));
            }
        }

        WHEN("more cards raise interrupts than there is room for") {
            bench.slow_address = MAD_REG_EVENT_TYPE;
            // The controller is being told about the first, and 16 can wait.
            for (std::uint16_t i = 1; i <= 18; ++i) {
                send_event(bench, {{i}, MAD_INT_ERROR}, i);
            }
            const std::size_t replies =
                event_frames(bench, MAD_FRAME_REPLY).size();
            bench.answer_now();
            send_event(bench, {{18}, MAD_INT_ERROR}, 18);
            panel.run_for(5 * ms);

            THEN("the last one is only taken once it is repeated") {
                REQUIRE(replies == 17);
                REQUIRE(event_frames(bench, MAD_FRAME_REPLY).size() == 18);
                REQUIRE(bench.events.size() == 18);
            }
        }

        WHEN("an EVENT message arrives twice") {
            send_event(bench, {{peer_handle}, MAD_INT_ERROR}, 7);
            send_event(bench, {{peer_handle}, MAD_INT_ERROR}, 7);
            panel.run_for(5 * ms);

            THEN("its controller is told once, and both get a reply") {
                REQUIRE(bench.events == Events{{MAD_EVENT_CARD_INTERRUPT,
                                                peer_handle, MAD_INT_ERROR}});
                REQUIRE(event_frames(bench, MAD_FRAME_REPLY).size() == 2);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
