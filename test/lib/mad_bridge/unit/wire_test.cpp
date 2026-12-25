/**
 * @file
 * @test
 * BRIDGE frames, checked against the offsets in section 8 of the transport
 * specification rather than against the library's own constants.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_wire Wire format
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** Where the control header starts in a frame. */
constexpr std::size_t header_at = 14;

/** Where the message starts in a frame. */
constexpr std::size_t body_at = 22;

/** A frame as it would be sent. */
using Bytes = std::array<std::uint8_t, MAD_CONTROL_FRAME_MAX>;

/**
 * A message in which every field has a value of its own.
 *
 * @return The message.
 */
mad_bridge_message distinct_message() {
    mad_bridge_message message{};
    message.sender.id = {{0x02, 0x11, 0x22, 0x33, 0x44, 0x55}};
    message.sender.has_card = true;
    message.sender.state_is_new = true;
    message.follows = {{0x02, 0x66, 0x77, 0x88, 0x99, 0xAA}};
    message.settings_lost = true;
    message.held.generation = 0x01020304;
    message.held.change = 0x05060708;
    message.held.coordinator = {{0x02, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5}};
    message.held.session = 0x090A;
    message.card = {0x1001, 0x1002, 0x1003, 0x1004, 0x1005};
    message.abilities = {.rates = 0x2001,
                         .inputs = 0x21,
                         .safe_size = 0x22,
                         .min_size = 0x23,
                         .receive_frames = 0x24,
                         .send_time_us = 0x2002,
                         .receive_time_us = 0x2003,
                         .max_delay_us = 0x2004,
                         .hot_plug = false,
                         .aux_power = true,
                         .capacity = 0x25};
    message.status = 0x3001;
    message.faults = 0x3002;
    message.restarts = 0x3003;
    message.settings.enable = 0x4001;
    message.settings.mute = 0x4002;
    message.settings.input_enable = 0x4003;
    message.settings.gain_left = 0x4004;
    message.settings.gain_right = 0x4005;
    for (std::uint16_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        message.settings.input_gain[i] = static_cast<std::uint16_t>(0x5001 + i);
        message.settings.input_pan[i] = static_cast<std::uint16_t>(0x6001 + i);
    }
    return message;
}

/**
 * A big-endian 16-bit number from the message part of a frame.
 *
 * @param bytes The frame.
 * @param offset Where it starts, counted from the end of the header.
 * @return The number.
 */
unsigned at(const Bytes &bytes, std::size_t offset) {
    return static_cast<unsigned>(bytes[body_at + offset] << 8 |
                                 bytes[body_at + offset + 1]);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A BRIDGE message in which every field is different}
 * @WHEN{It is written as a frame}
 * @THEN{Every field is where the specification puts it}
 * @END_SCENARIO
 */
TEST_CASE("BRIDGE frames follow the specified layout") {
    GIVEN("a BRIDGE message in which every field is different") {
        const mad_bridge_message message = distinct_message();

        WHEN("it is written as a frame") {
            Bytes bytes{};
            const std::size_t size =
                mad_write_bridge_frame(&message, bytes.data());

            THEN("the Ethernet and control headers are right") {
                REQUIRE(size == 14 + 8 + 134);
                const std::array<std::uint8_t, body_at> expected{
                    0x03, 0x4D, 0x41, 0x44, 0x00, 0x00, // to all bridges
                    0x02, 0x11, 0x22, 0x33, 0x44, 0x55, // from the sender
                    0x88, 0xB5,                         // EtherType
                    1,    2,    1,    0,                // BRIDGE request
                    0,    0,    0,    134};             // LENGTH
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    CAPTURE(i);
                    REQUIRE(bytes[i] == expected[i]);
                }
            }

            THEN("the bridge's own fields are in place") {
                REQUIRE(at(bytes, 0) == 0x0211);
                REQUIRE(at(bytes, 4) == 0x4455);
                REQUIRE(bytes[body_at + 6] == 0b101);
                REQUIRE(at(bytes, 8) == 0x0266);
                REQUIRE(bytes[body_at + 14] == 0b10);
                REQUIRE(at(bytes, 16) == 0x0102);
                REQUIRE(at(bytes, 18) == 0x0304);
                REQUIRE(at(bytes, 20) == 0x0506);
                REQUIRE(at(bytes, 24) == 0x02A1);
            }

            THEN("the declared values are in place") {
                for (std::size_t i = 0; i < 5; ++i) {
                    CAPTURE(i);
                    REQUIRE(at(bytes, 32 + 2 * i) == 0x1001 + i);
                }
                REQUIRE(at(bytes, 42) == 0x2001);
                REQUIRE(at(bytes, 44) == 0x2122);
                REQUIRE(at(bytes, 46) == 0x2324);
                REQUIRE(at(bytes, 48) == 0x2002);
                REQUIRE(at(bytes, 50) == 0x2003);
                REQUIRE(at(bytes, 52) == 0x2004);
                REQUIRE(bytes[body_at + 54] == 0b10);
                REQUIRE(bytes[body_at + 55] == 0x25);
            }

            THEN("untouched settings have a bit, unless they are lost") {
                mad_bridge_message untouched = message;
                untouched.settings_untouched = true;
                untouched.settings_lost = false;
                mad_write_bridge_frame(&untouched, bytes.data());
                REQUIRE(bytes[body_at + 14] == 0b100);
                mad_bridge_message read{};
                REQUIRE(mad_read_bridge_message(bytes.data() + body_at, 134,
                                                &read));
                REQUIRE(read.settings_untouched);
                bytes[body_at + 14] = 0b110;
                REQUIRE(mad_read_bridge_message(bytes.data() + body_at, 134,
                                                &read));
                REQUIRE(read.settings_lost);
                REQUIRE_FALSE(read.settings_untouched);
            }

            THEN("the card's state and settings are in place") {
                REQUIRE(at(bytes, 56) == 0x3001);
                REQUIRE(at(bytes, 58) == 0x3002);
                REQUIRE(at(bytes, 60) == 0x3003);
                for (std::size_t i = 0; i < 5; ++i) {
                    CAPTURE(i);
                    REQUIRE(at(bytes, 64 + 2 * i) == 0x4001 + i);
                }
                for (std::size_t i = 0; i < 15; ++i) {
                    CAPTURE(i);
                    REQUIRE(at(bytes, 74 + 2 * i) == 0x5001 + i);
                    REQUIRE(at(bytes, 104 + 2 * i) == 0x6001 + i);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A COMMAND message in which every field is different}
 * @WHEN{It is written as a frame and read again}
 * @THEN{Every field is where the specification puts it, and comes back}
 * @END_SCENARIO
 */
TEST_CASE("COMMAND frames follow the specified layout") {
    GIVEN("a COMMAND message in which every field is different") {
        constexpr mad_bridge_id from{{0x02, 0x11, 0x22, 0x33, 0x44, 0x55}};
        constexpr mad_bridge_id to{{0x02, 0x66, 0x77, 0x88, 0x99, 0xAA}};
        mad_command command{};
        command.controller.value = 0x0101;
        command.target.value = 0x0202;
        command.address = 0x08;
        command.opcode = MAD_OPCODE_WRITE;
        command.count = 2;
        command.route_dest = 0x0303;
        command.route_input = 0x0404;
        command.route_source = 0x0505;
        command.values[0] = 0x0606;
        command.values[1] = 0x0707;
        Bytes bytes{};

        WHEN("it is written as a frame") {
            const std::size_t size = mad_write_command_frame(
                &command, from, to, 0x1234, bytes.data());

            THEN("every field is in place") {
                REQUIRE(size == 14 + 8 + 16 + 4);
                REQUIRE(bytes[1] == 0x66);
                REQUIRE(bytes[7] == 0x11);
                REQUIRE(bytes[header_at + 1] == 2);
                REQUIRE(bytes[header_at + 2] == 5);
                REQUIRE(bytes[header_at + 4] == 0x12);
                REQUIRE(bytes[header_at + 7] == 20);
                REQUIRE(at(bytes, 0) == 0x0101);
                REQUIRE(at(bytes, 2) == 0x0202);
                REQUIRE(at(bytes, 4) == 0x0800);
                REQUIRE(at(bytes, 6) == 0x0200);
                REQUIRE(at(bytes, 8) == 0x0303);
                REQUIRE(at(bytes, 10) == 0x0404);
                REQUIRE(at(bytes, 12) == 0x0505);
                REQUIRE(at(bytes, 14) == 0);
                REQUIRE(at(bytes, 16) == 0x0606);
                REQUIRE(at(bytes, 18) == 0x0707);
            }

            THEN("it can be read again") {
                mad_command read{};
                REQUIRE(mad_read_command(bytes.data() + body_at, 20, &read));
                Bytes again{};
                mad_write_command_frame(&read, from, to, 0x1234, again.data());
                REQUIRE(again == bytes);
            }

            THEN("one that does not add up is refused") {
                mad_command read{};
                std::uint8_t *body = bytes.data() + body_at;
                REQUIRE_FALSE(mad_read_command(body, 15, &read));
                REQUIRE_FALSE(mad_read_command(body, 18, &read));
                body[6] = 0;
                REQUIRE_FALSE(mad_read_command(body, 16, &read));
                body[6] = 17;
                REQUIRE_FALSE(mad_read_command(body, 50, &read));
                body[5] = 2;
                body[6] = 2;
                REQUIRE_FALSE(mad_read_command(body, 16, &read));
            }
        }

        WHEN("it reads registers instead") {
            command.opcode = MAD_OPCODE_READ;
            const std::size_t size = mad_write_command_frame(
                &command, from, to, 0x1234, bytes.data());

            THEN("it holds no values") {
                REQUIRE(size == 14 + 8 + 16);
                mad_command read{};
                REQUIRE(mad_read_command(bytes.data() + body_at, 16, &read));
                REQUIRE(read.count == 2);
                REQUIRE(read.values[0] == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A reply to a COMMAND}
 * @WHEN{It is written as a frame and read again}
 * @THEN{It holds what was read, or only says how it went}
 * @END_SCENARIO
 */
TEST_CASE("COMMAND replies hold the values that were read") {
    GIVEN("a reply with two values") {
        constexpr mad_bridge_id from{{0x02, 0x11, 0x22, 0x33, 0x44, 0x55}};
        constexpr mad_bridge_id to{{0x02, 0x66, 0x77, 0x88, 0x99, 0xAA}};
        const mad_command_reply reply{MAD_RESULT_SUCCESS, 2, {0x0606, 0x0707}};
        Bytes bytes{};
        const std::size_t size = mad_write_command_reply_frame(
            &reply, from, to, 0x1234, bytes.data());
        mad_control_header header{};
        REQUIRE(
            mad_read_control_header(bytes.data() + header_at, size, &header));

        THEN("every field is in place") {
            REQUIRE(size == 14 + 8 + 4);
            REQUIRE(bytes[1] == 0x66);
            REQUIRE(bytes[header_at + 1] == 3);
            REQUIRE(bytes[header_at + 2] == 5);
            REQUIRE(bytes[header_at + 3] == 0);
            REQUIRE(bytes[header_at + 7] == 4);
            REQUIRE(at(bytes, 0) == 0x0606);
            REQUIRE(at(bytes, 2) == 0x0707);
        }

        WHEN("it is read") {
            mad_command_reply read{};

            THEN("the values come back") {
                REQUIRE(mad_read_command_reply(&header, bytes.data() + body_at,
                                               &read));
                REQUIRE(read.result == MAD_RESULT_SUCCESS);
                REQUIRE(read.count == 2);
                REQUIRE(read.values[1] == 0x0707);
            }

            THEN("one that does not add up is refused") {
                const auto is_read = [&] {
                    return mad_read_command_reply(
                        &header, bytes.data() + body_at, &read);
                };
                header.length = 3;
                REQUIRE_FALSE(is_read());
                header.length = 34;
                REQUIRE_FALSE(is_read());
                header.length = 0;
                header.result = 5;
                REQUIRE_FALSE(is_read());
                header.result = MAD_RESULT_REFUSED;
                REQUIRE(is_read());
                header.length = 2;
                REQUIRE_FALSE(is_read());
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{An EVENT message}
 * @WHEN{It and its reply are written as frames}
 * @THEN{Every field is where the specification puts it}
 * @END_SCENARIO
 */
TEST_CASE("EVENT frames follow the specified layout") {
    GIVEN("an EVENT message") {
        constexpr mad_bridge_id from{{0x02, 0x11, 0x22, 0x33, 0x44, 0x55}};
        constexpr mad_bridge_id to{{0x02, 0x66, 0x77, 0x88, 0x99, 0xAA}};
        const mad_card_event event{{0x0102}, 0x0304};
        Bytes bytes{};

        WHEN("it is written as a frame") {
            const std::size_t size =
                mad_write_event_frame(&event, from, to, 0x1234, bytes.data());

            THEN("every field is in place, and can be read again") {
                REQUIRE(size == 14 + 8 + 4);
                REQUIRE(bytes[1] == 0x66);
                REQUIRE(bytes[header_at + 1] == 2);
                REQUIRE(bytes[header_at + 2] == 6);
                REQUIRE(bytes[header_at + 5] == 0x34);
                REQUIRE(bytes[header_at + 7] == 4);
                REQUIRE(at(bytes, 0) == 0x0102);
                REQUIRE(at(bytes, 2) == 0x0304);
                mad_card_event read{};
                REQUIRE(mad_read_event(bytes.data() + body_at, 4, &read));
                REQUIRE(read.card.value == 0x0102);
                REQUIRE(read.flags == 0x0304);
                REQUIRE_FALSE(mad_read_event(bytes.data() + body_at, 6, &read));
            }
        }

        WHEN("its reply is written") {
            const std::size_t size =
                mad_write_event_reply_frame(to, from, 0x1234, bytes.data());

            THEN("it is a header and nothing else") {
                REQUIRE(size == 14 + 8);
                REQUIRE(bytes[1] == 0x11);
                REQUIRE(bytes[header_at + 1] == 3);
                REQUIRE(bytes[header_at + 2] == 6);
                REQUIRE(bytes[header_at + 5] == 0x34);
                REQUIRE(bytes[header_at + 7] == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A COORDINATOR message in which every field is different}
 * @WHEN{It is written as a frame and read again}
 * @THEN{Every field is where the specification puts it, and comes back}
 * @END_SCENARIO
 */
TEST_CASE("COORDINATOR frames follow the specified layout") {
    GIVEN("a COORDINATOR message in which every field is different") {
        const mad_bridge_message source = distinct_message();
        mad_coordinator_message message{};
        message.sender = source.sender;
        message.sender.state_is_new = false;
        message.sender.state_is_chosen = true;
        message.sender.startup_complete = true;
        message.held = source.held;
        message.followers = 0x0708;

        WHEN("it is written as a frame") {
            Bytes bytes{};
            const std::size_t size =
                mad_write_coordinator_frame(&message, bytes.data());

            THEN("every field is in place") {
                REQUIRE(size == 14 + 8 + 28);
                REQUIRE(at(bytes, 0) == 0x0211);
                REQUIRE(bytes[body_at + 6] == 0b1011);
                REQUIRE(at(bytes, 8) == 0x0102);
                REQUIRE(at(bytes, 14) == 0x0708);
                REQUIRE(at(bytes, 16) == 0x02A1);
                REQUIRE(at(bytes, 22) == 0x090A);
                REQUIRE(at(bytes, 24) == 0x0708);
                REQUIRE(bytes[header_at + 1] == 2);
                REQUIRE(bytes[header_at + 2] == 2);
                REQUIRE(bytes[header_at + 7] == 28);
            }

            THEN("it can be read again") {
                mad_coordinator_message read{};
                REQUIRE(mad_read_coordinator_message(bytes.data() + body_at, 28,
                                                     &read));
                Bytes again{};
                mad_write_coordinator_frame(&read, again.data());
                REQUIRE(again == bytes);
                REQUIRE_FALSE(mad_read_coordinator_message(
                    bytes.data() + body_at, 27, &read));
            }

            THEN("a state that claims to be both new and chosen is new") {
                bytes[body_at + 6] = 0b1111;
                mad_sender sender{};
                REQUIRE(mad_read_sender(bytes.data() + body_at, 28, &sender));
                REQUIRE(sender.state_is_new);
                REQUIRE_FALSE(sender.state_is_chosen);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Two bridges}
 * @WHEN{One asks the other for its state}
 * @THEN{The request goes to that bridge alone and holds only a header}
 * @END_SCENARIO
 */
TEST_CASE("GET_STATE requests are a header and nothing else") {
    GIVEN("two bridges") {
        const mad_bridge_id from{{0x02, 0, 0, 0, 0, 1}};
        const mad_bridge_id to{{0x02, 0, 0, 0, 0, 2}};

        WHEN("one asks the other for its state") {
            Bytes bytes{};
            const std::size_t size =
                mad_write_get_state_frame(from, to, 0x1234, bytes.data());

            THEN("the request goes to that bridge alone") {
                REQUIRE(size == 14 + 8);
                REQUIRE(bytes[5] == 2);
                REQUIRE(bytes[11] == 1);
                const std::array<std::uint8_t, 8> expected{1,    2,    4, 0,
                                                           0x12, 0x34, 0, 0};
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    CAPTURE(i);
                    REQUIRE(bytes[header_at + i] == expected[i]);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A BRIDGE frame}
 * @WHEN{It is read and written again}
 * @THEN{Nothing has changed}
 * @END_SCENARIO
 */
TEST_CASE("BRIDGE frames survive being read and written again") {
    GIVEN("a BRIDGE frame") {
        const mad_bridge_message message = distinct_message();
        Bytes bytes{};
        const std::size_t size = mad_write_bridge_frame(&message, bytes.data());

        WHEN("it is read and written again") {
            mad_ethernet_frame frame{};
            mad_control_header header{};
            mad_bridge_message read{};
            REQUIRE(mad_read_ethernet(bytes.data(), size, &frame));
            REQUIRE(mad_read_control_header(frame.payload, frame.payload_size,
                                            &header));
            REQUIRE(mad_read_bridge_message(frame.payload + 8, header.length,
                                            &read));
            Bytes again{};
            mad_write_bridge_frame(&read, again.data());

            THEN("nothing has changed") { REQUIRE(again == bytes); }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A BRIDGE frame}
 * @WHEN{It is cut short at every possible length}
 * @THEN{Its header is refused each time}
 * @END_SCENARIO
 */
TEST_CASE("Frames shorter than their LENGTH are refused") {
    GIVEN("a BRIDGE frame") {
        const mad_bridge_message message = distinct_message();
        Bytes bytes{};
        const std::size_t size = mad_write_bridge_frame(&message, bytes.data());

        WHEN("it is cut short at every possible length") {
            THEN("its header is refused each time") {
                mad_control_header header{};
                for (std::size_t cut = 0; cut < size - header_at; ++cut) {
                    CAPTURE(cut);
                    REQUIRE_FALSE(mad_read_control_header(
                        bytes.data() + header_at, cut, &header));
                }
                REQUIRE(mad_read_control_header(bytes.data() + header_at,
                                                size - header_at, &header));
            }

            THEN("a LENGTH that is wrong for BRIDGE is refused too") {
                mad_bridge_message read{};
                const std::uint8_t *body = bytes.data() + body_at;
                REQUIRE_FALSE(mad_read_bridge_message(body, 133, &read));
                REQUIRE_FALSE(mad_read_bridge_message(body, 135, &read));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Pairs of generation numbers}
 * @WHEN{Counting up from one reaches the other in fewer than 2^31 steps}
 * @THEN{The other is higher, even past the largest number}
 * @END_SCENARIO
 */
TEST_CASE("Generation numbers start again after the largest one") {
    GIVEN("pairs of generation numbers") {
        struct Pair {
            std::uint32_t higher;
            std::uint32_t lower;
        };
        constexpr std::uint32_t half = 0x80000000;
        for (const auto [higher, lower] :
             {Pair{2, 1}, Pair{1, UINT32_MAX}, Pair{5, UINT32_MAX - 5},
              // The most steps that count, which is 2^31 - 1.
              Pair{half, 1}, Pair{half - 1, UINT32_MAX},
              // It takes 2^31 steps up to the larger one, so the smaller one
              // is higher.
              Pair{1, half + 1},
              // 0 means that there is no state.
              Pair{1, 0}, Pair{UINT32_MAX, 0}}) {
            CAPTURE(higher, lower);

            WHEN(std::to_string(higher) + " is compared with " +
                 std::to_string(lower)) {
                THEN("only one of them is higher") {
                    REQUIRE(mad_generation_higher(higher, lower));
                    REQUIRE_FALSE(mad_generation_higher(lower, higher));
                    REQUIRE_FALSE(mad_generation_higher(higher, higher));
                    REQUIRE_FALSE(mad_generation_higher(lower, lower));
                }

                THEN("its version is newer, whatever the change number") {
                    const mad_state_version newer{higher, 1, {}};
                    const mad_state_version older{lower, 9, {}};
                    REQUIRE(mad_state_version_newer(newer, older));
                    REQUIRE_FALSE(mad_state_version_newer(older, newer));
                }
            }
        }

        WHEN("the next one is taken") {
            THEN("it is one higher, but never 0") {
                REQUIRE(mad_generation_after(0) == 1);
                REQUIRE(mad_generation_after(1) == 2);
                REQUIRE(mad_generation_after(UINT32_MAX - 1) == UINT32_MAX);
                REQUIRE(mad_generation_after(UINT32_MAX) == 1);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
