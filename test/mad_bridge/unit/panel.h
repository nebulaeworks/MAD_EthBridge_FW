/**
 * @file
 * @test
 * A bridge whose card is a controller, for tests that play the part of the
 * controller and of every other bridge.
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/** The ID of the controller. */
inline constexpr std::uint16_t controller_id = 0x0099;

/** The handle of the controller. */
inline constexpr std::uint16_t own_handle = 0x0701;

/** The handle of the other card, which can play audio. */
inline constexpr std::uint16_t peer_handle = 0x0702;

/**
 * A bridge whose card is a controller, and that follows a coordinator.
 */
struct Panel {
    /** The bridge under test. */
    Bench bench;

    /** The coordinator's state. */
    std::unique_ptr<mad_state> state{make_state({5, 1, old_id}, 0)};

    /** Starts the bridge and its card. */
    Panel() {
        add_card(*state, own_id, controller_id);
        state->cards[0].card.caps = MAD_CAP_HID;
        add_card(*state, peer_id, 0x0042);
        state->cards[1].card.caps = MAD_CAP_AUDIO_SINK;
        bench.hear_coordinator(*state);
        bench.answer_first_request(*state);
        bench.plug_in(controller_id, MAD_CAP_HID);
        run_for(500 * ms);
        REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);
        REQUIRE(bench.bridge->controller.is_active);
        bench.sent.clear();
    }

    /**
     * One of the card's registers.
     *
     * @param address Its address.
     * @return The register.
     */
    std::uint16_t &reg(std::uint8_t address) {
        return bench.registers.at(address / 2);
    }

    /**
     * Lets time pass, while the coordinator goes on announcing itself.
     *
     * @param duration How long, in nanoseconds.
     */
    void run_for(std::uint64_t duration) {
        const std::uint64_t end = bench.now + duration;
        while (bench.now < end) {
            bench.hear_announcement(*state);
            bench.run_for(std::min(end - bench.now, 50 * ms));
        }
    }

    /**
     * Has the coordinator publish a change that applies at once.
     */
    void publish() {
        ++state->version.change;
        bench.hear_coordinator(*state);
    }

    /**
     * Shows a command in the mailbox, and raises the interrupt for it.
     *
     * @param target Which card it is for.
     * @param address The first register.
     * @param opcode Whether it writes or reads.
     * @param count How many registers.
     * @param values What to write.
     */
    void show(std::uint16_t target, std::uint16_t address, std::uint16_t opcode,
              std::uint16_t count,
              std::initializer_list<std::uint16_t> values = {}) {
        reg(MAD_REG_MBOX_STATUS) = MAD_MAILBOX_PENDING;
        reg(MAD_REG_MBOX_TARGET) = target;
        reg(MAD_REG_MBOX_REG) = address;
        reg(MAD_REG_MBOX_LENGTH) = count;
        reg(MAD_REG_MBOX_OPCODE) = opcode;
        reg(MAD_REG_MBOX_RESULT) = 0xFFFF;
        std::uint8_t at = MAD_REG_MBOX_DATA_1;
        for (const std::uint16_t value : values) {
            reg(at) = value;
            at += 2;
        }
        bench.raise(MAD_INT_MAILBOX);
    }

    /**
     * Writes Host registers, and expects that to be complete at once unless the
     * coordinator is needed.
     *
     * @param address The first register.
     * @param values What to write.
     */
    void write_host(mad_host_register address,
                    std::initializer_list<std::uint16_t> values) {
        show(MAD_HOST_HANDLE, address, MAD_OPCODE_WRITE,
             static_cast<std::uint16_t>(values.size()), values);
        run_for(5 * ms);
    }

    /**
     * Reads a Host register.
     *
     * @param address The register.
     * @return Its value.
     */
    std::uint16_t read_host(mad_host_register address) {
        show(MAD_HOST_HANDLE, address, MAD_OPCODE_READ, 1);
        run_for(5 * ms);
        REQUIRE(reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
        REQUIRE(reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
        return reg(MAD_REG_MBOX_DATA_1);
    }

    /**
     * Takes the only command that the bridge has sent, and replies to it.
     *
     * @param to Which bridge it has to be for.
     * @param reply What to reply.
     * @return The command.
     */
    mad_command answer(mad_bridge_id to, const mad_command_reply &reply = {}) {
        const auto frames = commands_from(bench, MAD_FRAME_REQUEST);
        REQUIRE(frames.size() == 1);
        const Frame &frame = frames[0];
        REQUIRE(frame[5] == to.bytes[5]);
        mad_command command;
        REQUIRE(mad_read_command(
            frame.data() + MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE,
            frame.size() - MAD_ETHERNET_HEADER_SIZE - MAD_CONTROL_HEADER_SIZE,
            &command));
        Frame response(MAD_CONTROL_FRAME_MAX);
        response.resize(mad_write_command_reply_frame(
            &reply, to, own_id, request_id(frame), response.data()));
        bench.deliver(response);
        bench.sent.clear();
        run_for(5 * ms);
        return command;
    }
};

} // namespace mad::bridge::test::unit
