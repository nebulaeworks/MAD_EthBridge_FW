/**
 * @file
 * @test
 * One bridge that hears others played by hand: which state it takes over,
 * and which ones it refuses. These are cases that depend on exact timing,
 * so a whole simulated system rarely gets into them.
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_coordination Coordination
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** A frame, without its checksum. */
using Frame = std::vector<std::uint8_t>;

/** One millisecond, in nanoseconds. */
constexpr std::uint64_t ms = 1'000'000;

/** One second, in nanoseconds. */
constexpr std::uint64_t second = 1000 * ms;

/** The bridge under test. It has the lowest bridge ID. */
constexpr mad_bridge_id own_id{{0x02, 0, 0, 0, 0, 1}};

/** Another bridge. */
constexpr mad_bridge_id peer_id{{0x02, 0, 0, 0, 0, 2}};

/** The coordinator, until it is lost. */
constexpr mad_bridge_id old_id{{0x02, 0, 0, 0, 0, 9}};

/**
 * An established state that can be recognised.
 *
 * @param version Its version.
 * @param mark A value to recognise it by.
 * @return The state.
 */
std::unique_ptr<mad_state> make_state(mad_state_version version,
                                      std::uint16_t mark) {
    auto state = std::make_unique<mad_state>();
    state->version = version;
    state->rate = 480;
    state->on = true;
    state->host_status = MAD_HOST_STARTUP_COMPLETE;
    state->network_time_us = mark;
    return state;
}

/**
 * An established state that can be recognised, and takes three parts.
 *
 * @param version Its version.
 * @param mark A value to recognise it by.
 * @return The state.
 */
std::unique_ptr<mad_state> make_long_state(mad_state_version version,
                                           std::uint16_t mark) {
    auto state = make_state(version, mark);
    state->card_count = 24;
    for (std::uint8_t i = 0; i < 24; ++i) {
        state->cards[i].bridge = {{0x02, 0, 0, 0, 1, i}};
        state->cards[i].handle.value = static_cast<std::uint16_t>(1 + i);
    }
    REQUIRE(mad_state_part_count(state.get()) == 3);
    return state;
}

/**
 * A bridge with its own time, whose link is up.
 */
struct Bench {
    /** The bridge under test. */
    std::unique_ptr<mad_bridge> bridge{std::make_unique<mad_bridge>()};

    /** The time, in nanoseconds. */
    std::uint64_t now{};

    /** Every frame it has sent. */
    std::vector<Frame> sent;

    /** Starts the bridge. */
    Bench() {
        const mad_bridge_config config{own_id, 1, {}};
        mad_bridge_start(bridge.get(), {now}, &config);
        mad_bridge_set_link(bridge.get(), {now}, true);
    }

    /**
     * Lets time pass.
     *
     * @param duration How long, in nanoseconds.
     */
    void run_for(std::uint64_t duration) {
        const std::uint64_t end = now + duration;
        while (true) {
            mad_action action;
            while (mad_bridge_poll(bridge.get(), {now}, &action)) {
                if (action.kind == MAD_ACTION_SEND_FRAME) {
                    sent.emplace_back(action.frame,
                                      action.frame + action.frame_size);
                }
            }
            const std::uint64_t next = mad_bridge_next_poll(bridge.get()).ns;
            if (next > end) {
                break;
            }
            now = next;
        }
        now = end;
    }

    /**
     * Delivers a frame.
     *
     * @param frame The frame.
     */
    void deliver(const Frame &frame) {
        mad_bridge_receive(bridge.get(), {now}, frame.data(), frame.size());
        run_for(0);
    }

    /**
     * Delivers a BRIDGE message.
     *
     * @param from Who sends it.
     * @param follows Which coordinator it follows.
     * @param held Which state it holds, which is established.
     */
    void hear_bridge(mad_bridge_id from, mad_bridge_id follows,
                     mad_state_version held) {
        mad_bridge_message message{};
        message.sender = {from, false, true, false};
        message.follows = follows;
        message.held = held;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        deliver(frame);
    }

    /**
     * Delivers a BRIDGE message from a bridge whose card is READY.
     *
     * @param from Who sends it.
     */
    void hear_card(mad_bridge_id from) {
        mad_bridge_message message{};
        message.sender = {from, true, false, false};
        message.card.id = 0x0042;
        message.card.contract = MAD_VERSION_CODE(2, 0, 0);
        message.status = MAD_STATUS_READY;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        deliver(frame);
    }

    /**
     * Delivers an announcement from the old coordinator, and its state.
     *
     * @param state The state.
     */
    void hear_coordinator(const mad_state &state) {
        mad_coordinator_message message{};
        message.sender = {old_id, false, true, false};
        message.held = state.version;
        message.followers = 3;
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_coordinator_frame(&message, frame.data()));
        deliver(frame);
        send_state(state, {old_id, {}, 0});
    }

    /**
     * Delivers one part of a state.
     *
     * @param state The state.
     * @param envelope Who sends it, and to whom.
     * @param part The number of the part, from 0.
     */
    void send_part(const mad_state &state, const mad_state_envelope &envelope,
                   std::uint8_t part) {
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(
            mad_write_state_frame(&state, part, &envelope, frame.data()));
        deliver(frame);
    }

    /**
     * Delivers every part of a state.
     *
     * @param state The state.
     * @param envelope Who sends it, and to whom.
     */
    void send_state(const mad_state &state,
                    const mad_state_envelope &envelope) {
        for (std::uint8_t part = 0; part < mad_state_part_count(&state);
             ++part) {
            send_part(state, envelope, part);
        }
    }

    /**
     * The GET_STATE requests it has sent.
     *
     * @return Their frames, in order.
     */
    [[nodiscard]] std::vector<Frame> requests() const {
        std::vector<Frame> found;
        for (const Frame &frame : sent) {
            if (frame[15] == MAD_FRAME_REQUEST &&
                frame[16] == MAD_MESSAGE_GET_STATE) {
                found.push_back(frame);
            }
        }
        return found;
    }

    /**
     * The newest state it holds.
     *
     * @return The state.
     */
    [[nodiscard]] const mad_state &held() const {
        return *mad_store_held(&bridge->store);
    }
};

/**
 * The REQUEST_ID of a frame.
 *
 * @param frame The frame.
 * @return The number.
 */
std::uint16_t request_id(const Frame &frame) {
    return static_cast<std::uint16_t>(frame[18] << 8 | frame[19]);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that missed the last change before its coordinator was
 * lost, and another that did not}
 * @WHEN{It takes over}
 * @THEN{It fetches the newer state first, and publishes that as its own}
 * @END_SCENARIO
 */
TEST_CASE("A new coordinator takes over the newest state") {
    GIVEN("a bridge that missed the last change before the coordinator died") {
        Bench bench;
        const auto older = make_state({5, 1, old_id}, 111);
        const auto newer = make_state({5, 2, old_id}, 222);
        bench.hear_coordinator(*older);
        bench.run_for(2 * second);
        bench.hear_coordinator(*older);
        bench.sent.clear();
        bench.run_for(755 * ms);
        bench.hear_bridge(peer_id, old_id, newer->version);
        while (!mad_bridge_is_coordinator(bench.bridge.get())) {
            bench.hear_bridge(peer_id, old_id, newer->version);
            bench.run_for(1 * ms);
        }
        const auto requests = bench.requests();
        REQUIRE(requests.size() == 1);
        REQUIRE(requests[0][5] == peer_id.bytes[5]);

        WHEN("the other bridge replies") {
            bench.send_state(*newer,
                             {peer_id, own_id, request_id(requests[0])});
            bench.run_for(1 * ms);

            THEN("the newer state is published as its own") {
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(bench.held().version.generation == 6);
                REQUIRE(bench.held().version.change == 1);
                REQUIRE(mad_bridge_id_compare(bench.held().version.coordinator,
                                              own_id) == 0);
            }
        }

        WHEN("part of its reply is lost") {
            const auto longer = make_long_state(newer->version, 222);
            bench.send_part(*longer, {peer_id, own_id, request_id(requests[0])},
                            0);
            bench.run_for(101 * ms);
            const auto again = bench.requests();
            REQUIRE(again.size() == 2);
            REQUIRE(request_id(again[1]) != request_id(again[0]));
            bench.send_state(*longer, {peer_id, own_id, request_id(again[1])});
            bench.run_for(1 * ms);

            THEN("it asks again, and still takes over the newer state") {
                REQUIRE(bench.held().network_time_us == 222);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("part of every reply is lost") {
            const auto longer = make_long_state(newer->version, 222);
            for (std::size_t i = 0; i < 4; ++i) {
                const auto tries = bench.requests();
                REQUIRE(tries.size() == i + 1);
                bench.send_part(*longer,
                                {peer_id, own_id, request_id(tries[i])}, 0);
                bench.run_for(101 * ms);
            }

            THEN("it tries four times and then uses what it has") {
                REQUIRE(bench.requests().size() == 4);
                REQUIRE(bench.held().network_time_us == 111);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("a reply to some other request arrives") {
            bench.send_state(*newer, {peer_id, own_id,
                                      static_cast<std::uint16_t>(
                                          request_id(requests[0]) + 7)});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 111);
            }
        }

        WHEN("the other bridge never replies") {
            bench.run_for(200 * ms);

            THEN("it tries four times and then uses what it has") {
                const auto tries = bench.requests();
                REQUIRE(tries.size() == 4);
                for (std::size_t i = 1; i < tries.size(); ++i) {
                    REQUIRE(request_id(tries[i]) != request_id(tries[i - 1]));
                }
                REQUIRE(bench.held().network_time_us == 111);
                REQUIRE(bench.held().version.generation == 6);
            }
        }

        WHEN("the other bridge has no state after all") {
            const mad_state_envelope envelope{peer_id, own_id,
                                              request_id(requests[0])};
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(mad_write_no_state_frame(&envelope, frame.data()));
            bench.deliver(frame);
            bench.run_for(1 * ms);

            THEN("it uses what it has at once") {
                REQUIRE(bench.requests().size() == 1);
                REQUIRE(bench.held().version.generation == 6);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator}
 * @WHEN{A bridge that follows it holds a state that looks newer}
 * @THEN{It publishes its own under a higher generation}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator outranks every state its followers hold") {
    GIVEN("a coordinator that has published a state") {
        Bench bench;
        bench.run_for(3 * second);
        REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
        // Make its state established, so that it does not simply take over
        // the follower's.
        bench.bridge->store.current.is_new = false;
        REQUIRE(bench.held().version.generation == 1);

        WHEN("a follower holds one that it made before it restarted") {
            bench.hear_bridge(peer_id, own_id, {9, 4, own_id});
            bench.run_for(100 * ms);

            THEN("it publishes its own as the next generation") {
                REQUIRE(bench.held().version.generation == 10);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("a follower holds one from another coordinator") {
            bench.hear_bridge(peer_id, own_id, {1, 1, old_id});
            bench.run_for(100 * ms);

            THEN("equal generations are not enough") {
                REQUIRE(bench.held().version.generation == 2);
            }
        }

        WHEN("followers hold ones that go up to the largest generation") {
            bench.hear_bridge(peer_id, own_id, {0x80000000, 1, old_id});
            bench.run_for(100 * ms);
            REQUIRE(bench.held().version.generation == 0x80000001);
            bench.hear_bridge(peer_id, own_id, {UINT32_MAX, 1, old_id});
            bench.run_for(100 * ms);

            THEN("it starts again at 1, because 0 means no state") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }

        WHEN("a follower holds one from just before the numbers start again") {
            bench.hear_bridge(peer_id, own_id, {UINT32_MAX, 1, old_id});
            bench.run_for(100 * ms);

            THEN("its own is already higher") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }

        WHEN("a follower has not caught up yet") {
            bench.hear_bridge(peer_id, own_id, {});
            bench.run_for(100 * ms);

            THEN("the generation stays") {
                REQUIRE(bench.held().version.generation == 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows a coordinator}
 * @WHEN{States arrive that it should not take}
 * @THEN{It keeps the one it has}
 * @END_SCENARIO
 */
TEST_CASE("A follower never goes back to an older state") {
    GIVEN("a bridge that follows a coordinator") {
        Bench bench;
        const auto state = make_state({5, 2, old_id}, 222);
        bench.hear_coordinator(*state);
        REQUIRE(bench.held().network_time_us == 222);

        WHEN("an older state from the same coordinator arrives late") {
            bench.send_state(*make_state({5, 1, old_id}, 111), {old_id, {}, 0});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 222);
            }
        }

        WHEN("a bridge that it does not follow sends a state") {
            bench.send_state(*make_state({8, 1, peer_id}, 333),
                             {peer_id, {}, 0});

            THEN("it is ignored") {
                REQUIRE(bench.held().network_time_us == 222);
            }
        }

        WHEN("the coordinator announces a state that never arrives") {
            mad_coordinator_message message{};
            message.sender = {old_id, false, true, false};
            message.held = {5, 3, old_id};
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(mad_write_coordinator_frame(&message, frame.data()));
            bench.deliver(frame);
            bench.run_for(99 * ms);
            REQUIRE(bench.requests().empty());
            bench.run_for(12 * ms);

            THEN("it asks for it after 100 ms") {
                REQUIRE(bench.requests().size() == 1);
                REQUIRE(bench.requests()[0][5] == old_id.bytes[5]);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is receiving a state in three parts}
 * @WHEN{The parts arrive slowly, or one of them is lost}
 * @THEN{It asks for the state 100 ms after the last part that arrived}
 * @END_SCENARIO
 */
TEST_CASE("A bridge waits 100 ms after each part of a state") {
    GIVEN("a bridge that is receiving a state in three parts") {
        Bench bench;
        const mad_state_envelope to_all{old_id, {}, 0};
        const auto next = make_long_state({5, 3, old_id}, 333);
        bench.hear_coordinator(*make_state({5, 2, old_id}, 222));
        bench.send_part(*next, to_all, 0);
        bench.run_for(80 * ms);
        bench.send_part(*next, to_all, 1);
        bench.run_for(80 * ms);
        REQUIRE(bench.requests().empty());

        WHEN("the last part arrives 80 ms after the second") {
            bench.send_part(*next, to_all, 2);
            bench.run_for(200 * ms);

            THEN("it holds the state without having asked for it") {
                REQUIRE(bench.held().network_time_us == 333);
                REQUIRE(bench.requests().empty());
            }
        }

        WHEN("an earlier part is repeated") {
            bench.send_part(*next, to_all, 0);
            bench.run_for(99 * ms);

            THEN("the wait starts again") {
                REQUIRE(bench.requests().empty());
                bench.run_for(12 * ms);
                REQUIRE(bench.requests().size() == 1);
            }
        }

        WHEN("the last part never arrives") {
            bench.run_for(19 * ms);
            REQUIRE(bench.requests().empty());
            bench.run_for(12 * ms);
            auto requests = bench.requests();
            REQUIRE(requests.size() == 1);

            THEN("it waits as long for each part of the reply") {
                const mad_state_envelope reply{old_id, own_id,
                                               request_id(requests[0])};
                for (std::uint8_t part = 0; part < 2; ++part) {
                    bench.send_part(*next, reply, part);
                    bench.run_for(99 * ms);
                    REQUIRE(bench.requests().size() == 1);
                }
                bench.run_for(1 * ms);
                requests = bench.requests();
                REQUIRE(requests.size() == 2);
                REQUIRE(bench.held().network_time_us == 222);
                bench.send_state(*next,
                                 {old_id, own_id, request_id(requests[1])});
                REQUIRE(bench.held().network_time_us == 333);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that follows a coordinator and is synchronised}
 * @WHEN{A state arrives with a time to apply it}
 * @THEN{It waits for that time, unless it has passed or is too far ahead}
 * @END_SCENARIO
 */
TEST_CASE("A state takes effect at its time") {
    GIVEN("a bridge whose shared time is a year ahead of its own") {
        Bench bench;
        constexpr std::uint64_t year = 365ULL * 24 * 3600 * second;
        const auto first = make_state({5, 1, old_id}, 111);
        bench.hear_coordinator(*first);
        mad_bridge_set_clock(bench.bridge.get(), {bench.now},
                             {year + bench.now}, true);
        const auto next = make_state({5, 2, old_id}, 222);

        WHEN("the next state applies in 200 ms") {
            next->apply_at.ns = year + bench.now + 200 * ms;
            bench.hear_coordinator(*next);
            bench.run_for(199 * ms);
            REQUIRE(bench.held().network_time_us == 222);
            REQUIRE(bench.bridge->store.current.network_time_us == 111);
            bench.run_for(1 * ms);

            THEN("it takes effect then and not before") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }

        WHEN("its time has passed") {
            next->apply_at.ns = year + bench.now - 1;
            bench.hear_coordinator(*next);

            THEN("it takes effect at once") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }

        WHEN("its time is more than 1 s ahead") {
            next->apply_at.ns = year + bench.now + second + 1;
            bench.hear_coordinator(*next);

            THEN("the clocks do not agree and it takes effect at once") {
                REQUIRE(bench.bridge->store.current.network_time_us == 222);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that has heard as many others as it can keep track of}
 * @WHEN{It hears another}
 * @THEN{That one takes the place of the one that has been gone for longest}
 * @END_SCENARIO
 */
TEST_CASE("A new bridge takes the place of one that has gone") {
    GIVEN("a bridge whose list of others is full") {
        Bench bench;
        const auto other = [](std::size_t number) {
            return mad_bridge_id{
                {0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(number)}};
        };
        for (std::size_t i = 0; i < MAD_PEERS_MAX; ++i) {
            bench.hear_bridge(other(i), {}, {});
            bench.run_for(1 * ms);
        }
        const auto knows = [&bench](mad_bridge_id id) {
            return mad_bridge_find_peer(bench.bridge.get(), id) != nullptr;
        };

        WHEN("it hears another while they are all present") {
            bench.hear_bridge(peer_id, {}, {});

            THEN("there is no room for it") {
                REQUIRE_FALSE(knows(peer_id));
                REQUIRE(knows(other(0)));
            }
        }

        WHEN("it hears another after all but the first have gone") {
            bench.run_for(2 * second);
            bench.hear_bridge(other(0), {}, {});
            bench.run_for(2 * second);
            bench.hear_bridge(peer_id, {}, {});

            THEN("the second one, gone for longest, makes room") {
                REQUIRE(knows(peer_id));
                REQUIRE(knows(other(0)));
                REQUIRE_FALSE(knows(other(1)));
                REQUIRE(knows(other(2)));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator whose own card never answers}
 * @WHEN{The cards of other bridges fill the card list, or almost}
 * @THEN{Startup waits for the card only if there is room to list it}
 * @END_SCENARIO
 */
TEST_CASE("Startup does not wait for a card that does not fit") {
    GIVEN("a coordinator whose own card never answers") {
        Bench bench;
        mad_bridge_set_card_present(bench.bridge.get(), {bench.now}, true);
        const auto run_with = [&bench](std::size_t others) {
            for (int i = 0; i < 20; ++i) {
                for (std::size_t other = 0; other < others; ++other) {
                    bench.hear_card(
                        {{0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(other)}});
                }
                bench.run_for(1 * second);
            }
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
            REQUIRE(bench.held().card_count == others);
            return (bench.held().host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
        };

        WHEN("other cards fill the list") {
            const bool complete = run_with(MAD_CARDS_MAX);

            THEN("startup completes without it") { REQUIRE(complete); }
        }

        WHEN("there is room for one more") {
            const bool complete = run_with(MAD_CARDS_MAX - 1);

            THEN("startup waits for it") { REQUIRE_FALSE(complete); }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that has taken over a state with the highest handle}
 * @WHEN{New cards appear}
 * @THEN{They get handles that are free}
 * @END_SCENARIO
 */
TEST_CASE("Handles do not run out after the highest one") {
    GIVEN("a bridge that has taken over a state with the highest handle") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        state->card_count = 1;
        state->cards[0].bridge = old_id;
        state->cards[0].handle.value = UINT16_MAX;
        bench.run_for(2 * second);
        bench.hear_coordinator(*state);

        WHEN("enough new cards appear to pass the Host's handle") {
            // Once the coordinator is lost, so that it is not cut off.
            bench.run_for(800 * ms);
            for (std::uint8_t i = 0; i < 9; ++i) {
                bench.hear_card({{0x02, 0, 0, 0, 1, i}});
            }
            bench.run_for(500 * ms);
            REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));

            THEN("each has its own, and none is 0 or the Host's") {
                REQUIRE(bench.held().card_count == 10);
                std::set<std::uint16_t> handles;
                for (std::size_t i = 0; i < 10; ++i) {
                    handles.insert(bench.held().cards[i].handle.value);
                }
                REQUIRE(handles.size() == 10);
                REQUIRE_FALSE(handles.contains(0));
                REQUIRE_FALSE(handles.contains(MAD_HOST_HANDLE));
                REQUIRE(handles.contains(UINT16_MAX));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that holds a state}
 * @WHEN{A request reaches it through a switch that sends it everywhere}
 * @THEN{It replies only if the request is for itself}
 * @END_SCENARIO
 */
TEST_CASE("A bridge ignores messages for other bridges") {
    GIVEN("a bridge that holds a state") {
        Bench bench;
        bench.run_for(3 * second);
        const auto replies_to = [&bench](mad_bridge_id target) {
            bench.sent.clear();
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(
                mad_write_get_state_frame(peer_id, target, 77, frame.data()));
            bench.deliver(frame);
            bench.run_for(50 * ms);
            return std::ranges::count_if(bench.sent, [](const Frame &sent) {
                return sent[15] == MAD_FRAME_REPLY;
            });
        };

        WHEN("a request arrives for it") {
            const auto replies = replies_to(own_id);

            THEN("it replies") { REQUIRE(replies == 1); }
        }

        WHEN("a request arrives for another bridge") {
            const auto replies = replies_to(old_id);

            THEN("it does not reply") { REQUIRE(replies == 0); }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
