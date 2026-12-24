/**
 * @file
 * @test
 * One bridge on its own, for tests that play the part of every other bridge
 * by handing it frames.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/** A frame, without its checksum. */
using Frame = std::vector<std::uint8_t>;

/** One millisecond, in nanoseconds. */
inline constexpr std::uint64_t ms = 1'000'000;

/** One second, in nanoseconds. */
inline constexpr std::uint64_t second = 1000 * ms;

/** The bridge under test. It has the lowest bridge ID. */
inline constexpr mad_bridge_id own_id{{0x02, 0, 0, 0, 0, 1}};

/** Another bridge. */
inline constexpr mad_bridge_id peer_id{{0x02, 0, 0, 0, 0, 2}};

/** The coordinator, until it is lost. */
inline constexpr mad_bridge_id old_id{{0x02, 0, 0, 0, 0, 9}};

/**
 * An established state that can be recognised.
 *
 * @param version Its version.
 * @param mark A value to recognise it by.
 * @return The state.
 */
inline std::unique_ptr<mad_state> make_state(mad_state_version version,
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
inline std::unique_ptr<mad_state> make_long_state(mad_state_version version,
                                                  std::uint16_t mark) {
    auto state = make_state(version, mark);
    state->card_count = 24;
    for (std::uint8_t i = 0; i < 24; ++i) {
        state->cards[i].bridge = {{0x02, 0, 0, 0, 1, i}};
        state->cards[i].handle.value = static_cast<std::uint16_t>(1 + i);
        state->cards[i].abilities.capacity = MAD_CAPACITY;
    }
    REQUIRE(mad_state_part_count(state.get(), nullptr) == 3);
    return state;
}

/**
 * Adds a card that is there to a state, after those it lists already.
 *
 * @param state The state.
 * @param bridge The card's bridge.
 * @param card_id Its card ID.
 */
inline void add_card(mad_state &state, mad_bridge_id bridge,
                     std::uint16_t card_id) {
    mad_state_card &card = state.cards[state.card_count++];
    card.bridge = bridge;
    card.handle.value = static_cast<std::uint16_t>(0x700 + state.card_count);
    card.card.id = card_id;
    card.card.contract = MAD_VERSION_CODE(2, 0, 0);
    card.abilities.capacity = MAD_CAPACITY;
    card.present = true;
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

    /**
     * Starts the bridge.
     *
     * @param capacity Its CAPACITY.
     */
    explicit Bench(std::uint8_t capacity = MAD_CAPACITY) {
        mad_bridge_config config{own_id, 1, {}};
        config.abilities.capacity = capacity;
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
     * @param is_chosen Whether that state is chosen.
     */
    void hear_bridge(mad_bridge_id from, mad_bridge_id follows,
                     mad_state_version held, bool is_chosen = false) {
        mad_bridge_message message{};
        message.sender = {from, false, true, false, is_chosen};
        message.follows = follows;
        message.held = held;
        message.abilities.capacity = MAD_CAPACITY;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        deliver(frame);
    }

    /**
     * Delivers a BRIDGE message from a bridge whose card is READY.
     *
     * @param from Who sends it.
     * @param capacity Its CAPACITY.
     * @param follows Which coordinator it follows.
     */
    void hear_card(mad_bridge_id from, std::uint8_t capacity = MAD_CAPACITY,
                   mad_bridge_id follows = {}) {
        mad_bridge_message message{};
        message.follows = follows;
        message.abilities.capacity = capacity;
        message.sender = {from, true, false, false, false};
        message.card.id = 0x0042;
        message.card.contract = MAD_VERSION_CODE(2, 0, 0);
        message.status = MAD_STATUS_READY;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        deliver(frame);
    }

    /**
     * Delivers an announcement from the coordinator that made a state.
     *
     * @param state The state.
     */
    void hear_announcement(const mad_state &state) {
        mad_coordinator_message message{};
        message.sender = {state.version.coordinator, false, true, false,
                          state.is_chosen};
        message.held = state.version;
        message.followers = 3;
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_coordinator_frame(&message, frame.data()));
        deliver(frame);
    }

    /**
     * Delivers an announcement from the coordinator that made a state, and
     * then the state.
     *
     * @param state The state.
     */
    void hear_coordinator(const mad_state &state) {
        hear_announcement(state);
        send_state(state, {state.version.coordinator, {}, 0});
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
        frame.resize(mad_write_state_frame(&state, nullptr, part, &envelope,
                                           frame.data()));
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
        for (std::uint8_t part = 0;
             part < mad_state_part_count(&state, nullptr); ++part) {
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
     * Waits for the bridge to ask for settings, as it does once after it has
     * started, and replies.
     *
     * @param state The state to reply with, which has no settings.
     */
    void answer_first_request(const mad_state &state) {
        run_for(111 * ms);
        const auto asked = requests();
        REQUIRE(asked.size() == 1);
        send_state(state, {state.version.coordinator, own_id,
                           static_cast<std::uint16_t>(asked[0][18] << 8 |
                                                      asked[0][19])});
        sent.clear();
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
inline std::uint16_t request_id(const Frame &frame) {
    return static_cast<std::uint16_t>(frame[18] << 8 | frame[19]);
}

/**
 * The COMMAND frames that a bridge has sent.
 *
 * @param bench The bridge under test.
 * @param type Whether to look for requests or replies.
 * @return Their frames, in order.
 */
inline std::vector<Frame> commands_from(const Bench &bench,
                                        mad_frame_type type) {
    std::vector<Frame> found;
    for (const Frame &frame : bench.sent) {
        if (frame[15] == type && frame[16] == MAD_MESSAGE_COMMAND) {
            found.push_back(frame);
        }
    }
    return found;
}

} // namespace mad::bridge::test::unit
