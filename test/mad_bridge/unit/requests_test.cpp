/**
 * @file
 * @test
 * Commands between bridges: which ones are carried out, how often, and what
 * happens if nobody answers.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_commands Commands
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of the bridge's own card. */
constexpr std::uint16_t card_id = 0x0042;

/** The handle of the bridge's own card. */
constexpr std::uint16_t own_handle = 0x0701;

/**
 * Makes a command that writes one register of the bridge's own card.
 *
 * @param address The register.
 * @param value What to write.
 * @return The command.
 */
mad_command make_write(std::uint8_t address, std::uint16_t value) {
    mad_command command{};
    command.target.value = own_handle;
    command.address = address;
    command.opcode = MAD_OPCODE_WRITE;
    command.count = 1;
    command.values[0] = value;
    return command;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card has started}
 * @WHEN{It gets commands}
 * @THEN{It carries out each one that it may, once, and always replies}
 * @END_SCENARIO
 */
TEST_CASE("A bridge carries out a command once") {
    GIVEN("a bridge that follows a coordinator, with a card") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        add_card(*state, own_id, card_id);
        REQUIRE(state->cards[0].handle.value == own_handle);
        bench.bridge->card.identity.id = card_id;
        bench.bridge->card.identity.contract = MAD_VERSION_CODE(2, 0, 0);
        mad_own_settings &own = bench.bridge->card.own;
        own.known = true;
        own.card_id = card_id;
        bench.hear_coordinator(*state);
        for (int i = 0; i < 5; ++i) {
            bench.run_for(300 * ms);
            bench.hear_announcement(*state);
        }

        WHEN("its coordinator enables the card") {
            send(bench, make_write(MAD_REG_CONTROL, 1), old_id, 0x1234);

            THEN("it does so, and replies to the coordinator") {
                REQUIRE(own.values.enable == 1);
                const auto replies = commands_from(bench, MAD_FRAME_REPLY);
                REQUIRE(replies.size() == 1);
                REQUIRE(replies[0][5] == old_id.bytes[5]);
                REQUIRE(request_id(replies[0]) == 0x1234);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
            }

            THEN("it replies to a repeated one without carrying it out") {
                send(bench, make_write(MAD_REG_CONTROL, 0), old_id, 0x1235);
                bench.run_for(60 * ms);
                send(bench, make_write(MAD_REG_CONTROL, 1), old_id, 0x1234);
                REQUIRE(own.values.enable == 0);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).size() == 3);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
            }

            THEN("the same number is a new command after a second") {
                send(bench, make_write(MAD_REG_CONTROL, 0), old_id, 0x1235);
                for (int i = 0; i < 4; ++i) {
                    bench.run_for(251 * ms);
                    bench.hear_announcement(*state);
                }
                send(bench, make_write(MAD_REG_CONTROL, 1), old_id, 0x1234);
                REQUIRE(own.values.enable == 1);
            }

            THEN("the same number from another bridge is another command") {
                send(bench, make_write(MAD_REG_GAIN_L, 77), peer_id, 0x1234);
                REQUIRE(own.values.gain_left == 77);
            }
        }

        WHEN("another bridge writes to the card") {
            THEN("it may change the volume") {
                send(bench, make_write(MAD_REG_GAIN_L, 77), peer_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                REQUIRE(own.values.gain_left == 77);
            }

            THEN("it may not enable the card or an input") {
                for (const std::uint8_t address :
                     {MAD_REG_CONTROL, MAD_REG_INPUT_ENABLE}) {
                    send(bench, make_write(address, 1), peer_id, address);
                    REQUIRE(last_result(bench) == MAD_RESULT_NO_ANSWER);
                }
                REQUIRE(own.values.enable == 0);
                REQUIRE(own.values.input_enable == 0);
            }
        }

        WHEN("a command is for registers that may not be written") {
            constexpr std::array<std::uint8_t, 5> kept{
                MAD_REG_RATE, MAD_REG_INT_FLAGS, 0x80, 0xBE, 0x09};

            THEN("it is refused") {
                for (const std::uint8_t address : kept) {
                    send(bench, make_write(address, 1), old_id, address);
                    REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
                }
            }

            THEN("it may not tell the card to shut down either") {
                send(bench, make_write(MAD_REG_CONTROL, MAD_CONTROL_SHUTDOWN),
                     old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            }

            THEN("registers that only read are passed over") {
                mad_command command = make_write(MAD_REG_STATUS, 0xFF);
                send(bench, command, peer_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                command.count = 3;
                command.values[2] = 77;
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                REQUIRE(own.values.gain_left == 77);
            }

            THEN("it is refused as a whole if only some of them are") {
                mad_command command = make_write(MAD_REG_CONTROL, 1);
                command.count = 16;
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
                REQUIRE(own.values.enable == 0);
            }
        }

        WHEN("a command is for a card that is not there") {
            mad_command command = make_write(MAD_REG_GAIN_L, 77);

            THEN("it says so if it has another card's handle") {
                command.target.value = own_handle + 1;
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_UNKNOWN_TARGET);
            }

            THEN("it says so if the card has been swapped") {
                bench.bridge->card.identity.id = card_id + 1;
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_UNKNOWN_TARGET);
                REQUIRE(own.values.gain_left == 0);
            }

            THEN("it says so if that card is on another bridge") {
                add_card(*state, peer_id, card_id);
                ++state->version.change;
                bench.hear_coordinator(*state);
                command.target = state->cards[1].handle;
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_UNKNOWN_TARGET);
                REQUIRE(own.values.gain_left == 0);
            }

            THEN("there is no answer while the card is not known yet") {
                bench.bridge->card.identity = {};
                send(bench, command, old_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_NO_ANSWER);
            }
        }

        WHEN("another bridge asks for something that no Host does") {
            mad_command command = make_write(MAD_HOST_REG_RATE_REQUEST, 480);
            command.target.value = MAD_HOST_HANDLE;

            THEN("it is refused if that is a read") {
                command.opcode = MAD_OPCODE_READ;
                send(bench, command, peer_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            }

            THEN("it is refused if there is no such register") {
                command.address = 0x07;
                send(bench, command, peer_id, 1);
                REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            }
        }

        WHEN("more commands arrive in a second than it can remember") {
            constexpr std::uint16_t last = MAD_RECORDS_MAX + 1;
            for (std::uint16_t i = 1; i <= last; ++i) {
                bench.run_for(1 * ms);
                send(bench, make_write(MAD_REG_GAIN_L, i), peer_id, i);
            }

            THEN("it carries them all out") {
                REQUIRE(own.values.gain_left == last);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).size() == last);
            }

            THEN("it only forgets the oldest one") {
                send(bench, make_write(MAD_REG_GAIN_L, 100), peer_id, 2);
                REQUIRE(own.values.gain_left == last);
                send(bench, make_write(MAD_REG_GAIN_L, 100), peer_id, 1);
                REQUIRE(own.values.gain_left == 100);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card runs}
 * @WHEN{It gets commands that only the card can carry out}
 * @THEN{It replies once the card has done so, or can't any more}
 * @END_SCENARIO
 */
TEST_CASE("A bridge passes commands on to its card") {
    GIVEN("a bridge that follows a coordinator, with a card that runs") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        add_card(*state, own_id, card_id);
        state->cards[0].card.caps = MAD_CAP_AUDIO_SINK;
        bench.hear_coordinator(*state);
        bench.answer_first_request(*state);
        bench.plug_in(card_id, MAD_CAP_AUDIO_SINK);
        for (int i = 0; i < 10; ++i) {
            bench.hear_announcement(*state);
            bench.run_for(50 * ms);
        }
        REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);
        bench.sent.clear();

        mad_command read = make_write(0x60, 0);
        read.opcode = MAD_OPCODE_READ;
        read.count = 2;

        WHEN("a peer reads two of the card's own registers") {
            bench.registers[0x60 / 2] = 0x1234;
            bench.registers[0x62 / 2] = 0x5678;
            send(bench, read, peer_id, 1);

            THEN("the reply holds their values") {
                bench.run_for(5 * ms);
                const auto replies = commands_from(bench, MAD_FRAME_REPLY);
                REQUIRE(replies.size() == 1);
                const Frame &frame = replies[0];
                mad_control_header header;
                REQUIRE(mad_read_control_header(
                    frame.data() + MAD_ETHERNET_HEADER_SIZE,
                    frame.size() - MAD_ETHERNET_HEADER_SIZE, &header));
                mad_command_reply reply;
                REQUIRE(mad_read_command_reply(&header,
                                               frame.data() +
                                                   MAD_ETHERNET_HEADER_SIZE +
                                                   MAD_CONTROL_HEADER_SIZE,
                                               &reply));
                REQUIRE(reply.result == MAD_RESULT_SUCCESS);
                REQUIRE(reply.count == 2);
                REQUIRE(reply.values[0] == 0x1234);
                REQUIRE(reply.values[1] == 0x5678);
            }
        }

        WHEN("a peer turns off the interrupts that the bridge relies on") {
            send(bench, make_write(MAD_REG_INT_ENABLE, 0), peer_id, 1);
            bench.run_for(5 * ms);

            THEN("they stay on") {
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                REQUIRE(bench.registers[MAD_REG_INT_ENABLE / 2] ==
                        (MAD_INT_READY | MAD_INT_MAILBOX));
            }

            THEN("the reply has no values") {
                const Frame reply =
                    commands_from(bench, MAD_FRAME_REPLY).back();
                const auto nothing =
                    static_cast<std::uint16_t>(reply[20] << 8 | reply[21]);
                REQUIRE(nothing == 0);
            }
        }

        WHEN("the card is slow to answer") {
            bench.slow_address = read.address;
            send(bench, read, peer_id, 1);
            REQUIRE(bench.held_back.has_value());

            THEN("there is one reply, once it has, whatever else arrives") {
                send(bench, read, peer_id, 1);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).empty());
                for (std::uint16_t i = 0; i < MAD_RECORDS_MAX; ++i) {
                    send(bench, make_write(MAD_REG_GAIN_L, i), old_id, i);
                }
                bench.sent.clear();
                bench.answer_now();
                const auto replies = commands_from(bench, MAD_FRAME_REPLY);
                REQUIRE(replies.size() == 1);
                REQUIRE(replies[0][5] == peer_id.bytes[5]);
                REQUIRE(request_id(replies[0]) == 1);
            }

            THEN("there is no reply if the link has gone by then") {
                bench.sent.clear();
                mad_bridge_set_link(bench.bridge.get(), {bench.now}, false);
                bench.answer_now();
                REQUIRE(bench.sent.empty());
                mad_bridge_set_link(bench.bridge.get(), {bench.now}, true);
                bench.run_for(5 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).empty());
            }
        }

        WHEN("the card is swapped while several commands wait for it") {
            for (std::uint16_t i = 0; i < 3; ++i) {
                mad_command command = make_write(0x60, 77);
                command.address = static_cast<std::uint8_t>(0x60 + 2 * i);
                Frame frame(MAD_CONTROL_FRAME_MAX);
                frame.resize(mad_write_command_frame(&command, peer_id, own_id,
                                                     i, frame.data()));
                mad_bridge_receive(bench.bridge.get(), {bench.now},
                                   frame.data(), frame.size());
            }
            mad_bridge_set_card_present(bench.bridge.get(), {bench.now}, false);
            bench.plug_in(card_id + 1, MAD_CAP_AUDIO_SINK);

            THEN("they all fail, and none reaches the new card") {
                const auto replies = commands_from(bench, MAD_FRAME_REPLY);
                REQUIRE(replies.size() == 3);
                for (const Frame &frame : replies) {
                    REQUIRE(frame[17] == MAD_RESULT_NO_ANSWER);
                }
                bench.run_for(100 * ms);
                REQUIRE(bench.registers[0x60 / 2] == 0);
                REQUIRE(bench.registers[0x62 / 2] == 0);
                REQUIRE(bench.registers[0x64 / 2] == 0);
            }
        }

        WHEN("more commands wait for the card than there is room for") {
            for (std::uint16_t i = 0; i < MAD_JOBS_MAX; ++i) {
                Frame frame(MAD_CONTROL_FRAME_MAX);
                frame.resize(mad_write_command_frame(&read, peer_id, own_id, i,
                                                     frame.data()));
                mad_bridge_receive(bench.bridge.get(), {bench.now},
                                   frame.data(), frame.size());
            }
            bench.run_for(19 * ms);

            THEN("the last one is carried out when it is repeated") {
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).size() ==
                        MAD_JOBS_MAX - 1);
                send(bench, read, peer_id, MAD_JOBS_MAX - 1);
                bench.run_for(5 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).size() ==
                        MAD_JOBS_MAX);
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a mixer that runs}
 * @WHEN{Another bridge writes to registers of the mixer}
 * @THEN{Those that the bridge does not look after reach the card, together}
 * @END_SCENARIO
 */
TEST_CASE("A bridge passes on what it does not look after itself") {
    GIVEN("a bridge that follows a coordinator, with a mixer") {
        constexpr std::uint16_t caps =
            MAD_CAP_MIXER | MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;
        constexpr std::uint8_t last_gain = MAD_REG_INPUT_GAIN_1 + 2 * 14;
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        add_card(*state, own_id, card_id);
        state->cards[0].card.caps = caps;
        bench.hear_coordinator(*state);
        bench.answer_first_request(*state);
        bench.plug_in(card_id, caps);
        for (int i = 0; i < 10; ++i) {
            bench.hear_announcement(*state);
            bench.run_for(50 * ms);
        }
        REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);

        for (const std::uint8_t address : {0x20, 0x60}) {
            WHEN("the register is the card's own, at " +
                 std::to_string(address)) {
                send(bench, make_write(address, 0x1234), peer_id, 1);
                bench.run_for(5 * ms);

                THEN("it reaches the card") {
                    REQUIRE(bench.registers.at(address / 2) == 0x1234);
                    REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                }
            }
        }

        WHEN("the last gain and the first pan are written together") {
            mad_command command = make_write(last_gain, 0x1111);
            command.count = 2;
            command.values[1] = 0x2222;
            bench.slow_address = last_gain;
            send(bench, command, peer_id, 1);

            THEN("they reach the card together") {
                const mad_card_action action =
                    bench.held_back.value_or(mad_card_action{});
                REQUIRE(action.count == 2);
                REQUIRE(action.values[1] == 0x2222);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a card to enable on another bridge}
 * @WHEN{The other bridge answers, refuses, or does neither}
 * @THEN{The coordinator goes on, or tries again}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator repeats a command until it is carried out") {
    GIVEN("a coordinator whose system has just started up") {
        Bench bench;
        for (int i = 0; commands_from(bench, MAD_FRAME_REQUEST).empty(); ++i) {
            REQUIRE(i < 200);
            bench.hear_card(peer_id, MAD_CAPACITY, own_id);
            for (int j = 0;
                 j < 100 && commands_from(bench, MAD_FRAME_REQUEST).empty();
                 ++j) {
                bench.run_for(1 * ms);
            }
        }
        const Frame first = commands_from(bench, MAD_FRAME_REQUEST).front();
        const mad_state_card *entry =
            mad_state_find_card(&bench.held(), peer_id);
        REQUIRE(entry != nullptr);

        THEN("it enables the card, with one command") {
            mad_command command{};
            REQUIRE(mad_read_command(first.data() + 22, first.size() - 22,
                                     &command));
            REQUIRE(first[5] == peer_id.bytes[5]);
            REQUIRE(command.controller.value == 0);
            REQUIRE(command.target.value == entry->handle.value);
            REQUIRE(command.address == MAD_REG_CONTROL);
            REQUIRE(command.values[0] == 1);
        }

        WHEN("the other bridge does not answer") {
            bench.run_for(90 * ms);

            THEN("the command is sent four times in all, unchanged") {
                const auto sent = commands_from(bench, MAD_FRAME_REQUEST);
                REQUIRE(sent.size() == 4);
                for (const Frame &frame : sent) {
                    REQUIRE(frame == first);
                }
            }

            THEN("it tries again later, as a new command") {
                bench.run_for(250 * ms);
                const auto sent = commands_from(bench, MAD_FRAME_REQUEST);
                REQUIRE(sent.size() > 4);
                REQUIRE(request_id(sent.back()) != request_id(first));
            }
        }

        WHEN("the other bridge answers") {
            const auto answer = [&](mad_result result, mad_bridge_id from,
                                    int id_offset = 0) {
                const mad_command_reply reply{result, 0, {}};
                Frame frame(MAD_CONTROL_FRAME_MAX);
                frame.resize(mad_write_command_reply_frame(
                    &reply, from, own_id,
                    static_cast<std::uint16_t>(request_id(first) + id_offset),
                    frame.data()));
                bench.deliver(frame);
            };

            THEN("an answer to something else does not count") {
                answer(MAD_RESULT_SUCCESS, peer_id, 1);
                bench.run_for(25 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() == 2);
            }

            THEN("the coordinator is satisfied if it was carried out") {
                answer(MAD_RESULT_SUCCESS, peer_id);
                bench.run_for(500 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() == 1);
            }

            THEN("it tries again a little later if it was not") {
                answer(MAD_RESULT_UNKNOWN_TARGET, peer_id);
                bench.run_for(150 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() == 1);
                bench.run_for(110 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() > 1);
            }

            THEN("an answer from anyone else does not count") {
                answer(MAD_RESULT_SUCCESS, old_id);
                bench.run_for(25 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() == 2);
            }
        }

        WHEN("the link goes down") {
            mad_bridge_set_link(bench.bridge.get(), {bench.now}, false);
            bench.sent.clear();
            bench.run_for(500 * ms);

            THEN("nothing is sent any more") { REQUIRE(bench.sent.empty()); }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
