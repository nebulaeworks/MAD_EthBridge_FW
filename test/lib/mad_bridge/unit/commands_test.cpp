/**
 * @file
 * @test
 * Commands between bridges: which ones are carried out, how often, and what
 * happens if nobody answers.
 */

#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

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

/**
 * Delivers a command.
 *
 * @param bench The bridge under test.
 * @param command The command.
 * @param from Who sends it.
 * @param id Its REQUEST_ID.
 */
void send(Bench &bench, const mad_command &command, mad_bridge_id from,
          std::uint16_t id) {
    Frame frame(MAD_CONTROL_FRAME_MAX);
    frame.resize(
        mad_write_command_frame(&command, from, own_id, id, frame.data()));
    bench.deliver(frame);
}

/**
 * The result in the last reply that the bridge has sent.
 *
 * @param bench The bridge under test, which has sent one.
 * @return The result.
 */
int last_result(const Bench &bench) {
    const auto replies = commands_from(bench, MAD_FRAME_REPLY);
    REQUIRE_FALSE(replies.empty());
    return replies.back()[17];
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
        mad_own_settings &own = bench.bridge->card.own;
        own.known = true;
        own.card_id = card_id;
        bench.hear_coordinator(*state);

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
                    REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
                }
                REQUIRE(own.values.enable == 0);
                REQUIRE(own.values.input_enable == 0);
            }
        }

        WHEN("a command is for registers that may not be written") {
            constexpr std::array<std::uint8_t, 5> kept{
                MAD_REG_RATE, MAD_REG_INT_FLAGS, MAD_REG_STATUS, 0x80, 0xFE};

            THEN("it is refused") {
                for (const std::uint8_t address : kept) {
                    send(bench, make_write(address, 1), old_id, address);
                    REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
                }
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
        }

        WHEN("more commands arrive in a second than it can remember") {
            for (std::uint16_t i = 1; i <= MAD_COMMANDS_MAX + 1; ++i) {
                send(bench, make_write(MAD_REG_GAIN_L, i), peer_id, i);
            }

            THEN("it ignores the last one until there is room") {
                REQUIRE(own.values.gain_left == MAD_COMMANDS_MAX);
                REQUIRE(commands_from(bench, MAD_FRAME_REPLY).size() ==
                        MAD_COMMANDS_MAX);
                bench.run_for(1001 * ms);
                constexpr std::uint16_t last = MAD_COMMANDS_MAX + 1;
                send(bench, make_write(MAD_REG_GAIN_L, last), peer_id, last);
                REQUIRE(own.values.gain_left == last);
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
            const auto answer = [&](mad_result result, mad_bridge_id from) {
                Frame reply(MAD_CONTROL_FRAME_MAX);
                reply.resize(mad_write_command_reply_frame(
                    result, from, own_id, request_id(first), reply.data()));
                bench.deliver(reply);
            };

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
