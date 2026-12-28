/**
 * @file
 * @test
 * One bridge on its own, for tests that play the part of every other bridge
 * by handing it frames.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

extern "C" {
#include "internal.h"
}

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

    /** The registers of its card, by address divided by 2. */
    std::array<std::uint16_t, 128> registers{};

    /** What they hold after a reset. */
    std::array<std::uint16_t, 128> reset_values{};

    /** Every event it has given to its card: the type, the card that it is
     * about, and the flags. */
    std::vector<std::array<std::uint16_t, 3>> events;

    /** Everything it has told its audio to do. */
    std::vector<mad_audio_plan> plans;

    /** How the inputs of its card are doing, for when it asks. */
    mad_audio_report audio_report{};

    /** Whether plug_in() has been called. Otherwise nothing answers for the
     * card, and a test can play its part. */
    bool has_card{};

    /** A register, if any. The card takes long over reads and writes that begin
     * there, until answer_now() is called. */
    std::optional<std::uint8_t> slow_address;

    /** The read or write that it has not answered yet. */
    std::optional<mad_card_action> held_back;

    /**
     * What the controller's parts know of the bridge, as they are given it.
     *
     * @return The world, valid until the bridge changes.
     */
    [[nodiscard]] mad_controller_world controller_world() const {
        return mad_bridge_controller_world(bridge.get(), {now});
    }

    /**
     * Starts the bridge.
     *
     * @param capacity Its CAPACITY.
     * @param is_power_on Whether its power has just been connected.
     */
    explicit Bench(std::uint8_t capacity = MAD_CAPACITY,
                   bool is_power_on = false) {
        mad_bridge_config config{own_id, 1, {}};
        config.abilities.capacity = capacity;
        config.is_power_on = is_power_on;
        REQUIRE(mad_bridge_start(bridge.get(), sizeof *bridge, {now},
                                 &config) == bridge.get());
        mad_bridge_set_link(bridge.get(), {now}, true);
    }

    /**
     * Plugs in a card that is READY and does nothing but hold registers.
     *
     * @param card_id Its card ID.
     * @param caps Its CAPS.
     */
    void plug_in(std::uint16_t card_id, std::uint16_t caps) {
        has_card = true;
        reset_values.fill(0);
        reset_values[MAD_REG_ID / 2] = card_id;
        reset_values[MAD_REG_CONTRACT / 2] = MAD_VERSION_CODE(2, 0, 0);
        reset_values[MAD_REG_CAPS / 2] = caps;
        reset_values[MAD_REG_RATES / 2] = MAD_RATE_48000;
        reset_values[MAD_REG_STATUS / 2] = MAD_STATUS_READY;
        reset_values[MAD_REG_INT_ENABLE / 2] = 0x0051;
        registers = reset_values;
        mad_bridge_set_card_present(bridge.get(), {now}, true);
        run_for(0);
    }

    /**
     * Does what the bridge asks for.
     *
     * @param action What it asks for.
     */
    void carry_out(const mad_action &action) {
        if (action.kind == MAD_ACTION_SEND_FRAME) {
            sent.emplace_back(action.frame.bytes,
                              action.frame.bytes + action.frame.size);
        } else if (action.kind == MAD_ACTION_AUDIO_PLAN) {
            plans.push_back(action.plan);
        } else if (action.kind == MAD_ACTION_AUDIO_REPORT) {
            mad_bridge_audio_report(bridge.get(), {now}, &audio_report);
        } else if (action.kind == MAD_ACTION_CARD) {
            carry_out_card(action.card);
        }
    }

    /**
     * Does what the bridge asks of the card.
     *
     * @param action What it asks for.
     */
    void carry_out_card(const mad_card_action &action) {
        const std::size_t first = action.address / 2;
        if (!has_card) {
            return;
        } else if (action.kind == MAD_CARD_ACTION_POWER ||
                   (action.kind == MAD_CARD_ACTION_RESET && action.on)) {
            registers = reset_values;
        } else if (slow_address == action.address &&
                   (action.kind == MAD_CARD_ACTION_READ ||
                    action.kind == MAD_CARD_ACTION_WRITE)) {
            held_back = action;
        } else if (action.kind == MAD_CARD_ACTION_READ) {
            mad_bridge_card_done(bridge.get(), {now}, true, &registers[first]);
        } else if (action.kind == MAD_CARD_ACTION_WRITE) {
            for (std::size_t i = 0; i < action.count; ++i) {
                registers.at(first + i) = action.address == MAD_REG_INT_FLAGS
                                              ? std::uint16_t{0}
                                              : action.values[i];
            }
            mad_bridge_card_done(bridge.get(), {now}, true, nullptr);
            if (action.address == MAD_REG_EVENT_TYPE) {
                REQUIRE(action.count == 3);
                events.push_back(
                    {action.values[0], action.values[1], action.values[2]});
            }
            if (action.address == MAD_REG_INT_FLAGS) {
                mad_bridge_set_card_interrupt(bridge.get(), {now}, false);
            }
        }
    }

    /**
     * Has the card answer whatever it has held back since slow_address was set,
     * and be quick again.
     */
    void answer_now() {
        slow_address.reset();
        if (held_back) {
            carry_out_card(*held_back);
            held_back.reset();
        }
        run_for(0);
    }

    /**
     * Has the card raise interrupts, which pulls INT_N low.
     *
     * @param flags The bits to set in INT_FLAGS.
     */
    void raise(std::uint16_t flags) {
        registers[MAD_REG_INT_FLAGS / 2] |= flags;
        mad_bridge_set_card_interrupt(bridge.get(), {now}, true);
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
                carry_out(action);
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
     * Delivers a BRIDGE message from a bridge whose card runs, and can both
     * send and receive audio at 48 kHz.
     *
     * @param from Who sends it.
     * @param follows Which coordinator it follows.
     * @param is_enabled Whether its card is enabled.
     * @param faults The faults that it says the card has.
     */
    void hear_audio_card(mad_bridge_id from, mad_bridge_id follows,
                         bool is_enabled = true, std::uint16_t faults = 0) {
        mad_bridge_message message{};
        message.faults = faults;
        message.sender = {from, true, false, false, false};
        message.follows = follows;
        message.card.id = 0x0042;
        message.card.contract = MAD_VERSION_CODE(2, 0, 0);
        message.card.caps = MAD_CAP_AUDIO_SINK | MAD_CAP_AUDIO_SOURCE;
        message.card.rates = MAD_RATE_48000;
        message.status = MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
        message.card.input_count = 8;
        message.abilities = {.rates = MAD_RATE_48000,
                             .inputs = 8,
                             .safe_size = 6,
                             .min_size = 1,
                             .receive_frames = 1,
                             .send_time_us = 50,
                             .receive_time_us = 50,
                             .max_delay_us = 2000,
                             .hot_plug = true,
                             .aux_power = false,
                             .capacity = MAD_CAPACITY};
        message.settings.enable = is_enabled ? 1 : 0;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        deliver(frame);
    }

    /**
     * Delivers a REPORT message about one input.
     *
     * @param from Who sends it.
     * @param card The handle of the card that receives.
     * @param entry How the input is doing.
     */
    void hear_report(mad_bridge_id from, std::uint16_t card,
                     const mad_input_report &entry) {
        mad_card_report report{};
        report.card.value = card;
        report.audio.count = 1;
        report.audio.inputs[0] = entry;
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_report_frame(&report, from, frame.data()));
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

/**
 * Delivers a command.
 *
 * @param bench The bridge under test.
 * @param command The command.
 * @param from Who sends it.
 * @param id Its REQUEST_ID.
 */
inline void send(Bench &bench, const mad_command &command, mad_bridge_id from,
                 std::uint16_t id) {
    Frame frame(MAD_CONTROL_FRAME_MAX);
    frame.resize(
        mad_write_command_frame(&command, from, own_id, id, frame.data()));
    bench.deliver(frame);
}

/**
 * The result in the last reply to a command that a bridge has sent.
 *
 * @param bench The bridge under test, which has sent one.
 * @return The result.
 */
inline int last_result(const Bench &bench) {
    const auto replies = commands_from(bench, MAD_FRAME_REPLY);
    REQUIRE_FALSE(replies.empty());
    return replies.back()[17];
}

} // namespace mad::bridge::test::unit
