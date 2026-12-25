/**
 * @file
 * @test
 * The mailbox of a bridge's own controller: which commands it carries out
 * itself, which ones it passes on, and what the controller reads afterwards.
 */

#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

#include "panel.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_controller Controller
 * @ingroup mad_bridge_test_unit
 * @{
 */

/**
 * @START_SCENARIO
 * @GIVEN{A controller on a bridge that follows a coordinator}
 * @WHEN{It shows commands in its mailbox}
 * @THEN{Each one is carried out by the right bridge, and completed}
 * @END_SCENARIO
 */
TEST_CASE("A bridge carries out the commands in a mailbox") {
    GIVEN("a controller") {
        Panel panel;

        WHEN("it reads several Host registers") {
            panel.show(MAD_HOST_HANDLE, MAD_HOST_REG_SELF_HANDLE,
                       MAD_OPCODE_READ, 3);
            panel.run_for(5 * ms);

            THEN("its own bridge answers") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
                REQUIRE(panel.reg(0xA0) == own_handle);
                REQUIRE(panel.reg(0xA2) == 0);
                REQUIRE(panel.reg(0xA4) == 2);
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
            }
        }

        WHEN("it writes only selections") {
            panel.write_host(MAD_HOST_REG_CARD_INDEX, {1, 0, peer_handle, 3});

            THEN("its own bridge keeps them") {
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
                REQUIRE(panel.read_host(MAD_HOST_REG_CARD_HANDLE) ==
                        peer_handle);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_DEST) ==
                        peer_handle);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_INPUT) == 3);
            }
        }

        WHEN("it selects a card that is not there") {
            panel.write_host(MAD_HOST_REG_CARD_INDEX, {2, 0, peer_handle});

            THEN("that is refused, and no selection changes") {
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_REFUSED);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_DEST) == 0);
            }
        }

        WHEN("it writes selections and applies them at once") {
            panel.write_host(MAD_HOST_REG_ROUTE_DEST,
                             {peer_handle, 3, own_handle, 1});
            const mad_command command = panel.answer(old_id);

            THEN("the coordinator only gets the rest, with the selections") {
                REQUIRE(command.controller.value == own_handle);
                REQUIRE(command.target.value == MAD_HOST_HANDLE);
                REQUIRE(command.address == MAD_HOST_REG_ROUTE_APPLY);
                REQUIRE(command.count == 1);
                REQUIRE(command.values[0] == 1);
                REQUIRE(command.route_dest == peer_handle);
                REQUIRE(command.route_input == 3);
                REQUIRE(command.route_source == own_handle);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
            }
        }

        WHEN("it writes to another card") {
            THEN("a volume goes straight to the card's bridge") {
                panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 2,
                           {10, 20});
                panel.run_for(5 * ms);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_PENDING);
                const mad_command command = panel.answer(peer_id);
                REQUIRE(command.count == 2);
                REQUIRE(command.values[1] == 20);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
            }

            THEN("ENABLE goes to the coordinator") {
                panel.show(peer_handle, MAD_REG_CONTROL, MAD_OPCODE_WRITE, 1,
                           {1});
                panel.run_for(5 * ms);
                (void)panel.answer(old_id);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
            }
        }

        WHEN("it reads from another card") {
            panel.show(peer_handle, 0x60, MAD_OPCODE_READ, 2);
            panel.run_for(5 * ms);
            (void)panel.answer(peer_id, {.result = MAD_RESULT_SUCCESS,
                                         .count = 2,
                                         .values = {0x1234, 0x5678}});

            THEN("it gets the values") {
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
                REQUIRE(panel.reg(0xA0) == 0x1234);
                REQUIRE(panel.reg(0xA2) == 0x5678);
            }
        }

        WHEN("it reads its own registers") {
            panel.reg(0x60) = 0x4321;
            panel.show(own_handle, 0x60, MAD_OPCODE_READ, 1);
            panel.run_for(5 * ms);

            THEN("no other bridge is needed") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(0xA0) == 0x4321);
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
            }
        }

        WHEN("the other bridge does not answer") {
            panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 1, {10});
            panel.run_for(100 * ms);

            THEN("the command fails, and the next one is carried out") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_NO_ANSWER);
                REQUIRE(panel.read_host(MAD_HOST_REG_ID) == MAD_HOST_ID_VALUE);
            }
        }

        WHEN("it shows a command that makes no sense") {
            struct Wrong {
                std::uint16_t target;
                std::uint16_t address;
                std::uint16_t opcode;
                std::uint16_t count;
                int result;
            };
            const std::vector<Wrong> all{
                {MAD_HOST_HANDLE, 0x04, 2, 1, MAD_RESULT_REFUSED},
                {MAD_HOST_HANDLE, 0x04, 1, 0, MAD_RESULT_REFUSED},
                {MAD_HOST_HANDLE, 0x04, 1, 17, MAD_RESULT_REFUSED},
                {MAD_HOST_HANDLE, 0x05, 1, 1, MAD_RESULT_REFUSED},
                {MAD_HOST_HANDLE, 0x104, 1, 1, MAD_RESULT_REFUSED},
                {MAD_HOST_HANDLE, 0xFE, 1, 2, MAD_RESULT_REFUSED},
                {peer_handle, MAD_REG_RATE, 0, 1, MAD_RESULT_REFUSED},
                {0x0777, 0x04, 1, 1, MAD_RESULT_UNKNOWN_TARGET}};

            THEN("it is completed with an error") {
                for (const Wrong &wrong : all) {
                    CAPTURE(wrong.target, wrong.address, wrong.count);
                    panel.show(wrong.target, wrong.address, wrong.opcode,
                               wrong.count);
                    panel.run_for(5 * ms);
                    REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) ==
                            MAD_MAILBOX_COMPLETE);
                    REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == wrong.result);
                }
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
            }
        }

        WHEN("it writes to a card that is absent") {
            panel.state->cards[1].present = false;
            panel.publish();
            panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 1, {10});
            panel.run_for(5 * ms);

            THEN("the command fails at once, and nothing is sent") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_NO_ANSWER);
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
            }
        }

        WHEN("it is swapped while the bridge reads its mailbox") {
            panel.bench.slow_address = MAD_REG_MBOX_STATUS;
            panel.show(MAD_HOST_HANDLE, MAD_HOST_REG_ID, MAD_OPCODE_READ, 1);
            panel.run_for(1 * ms);
            REQUIRE(panel.bench.held_back);
            mad_bridge_set_card_present(panel.bench.bridge.get(),
                                        {panel.bench.now}, false);
            panel.bench.answer_now();
            panel.bench.plug_in(controller_id, MAD_CAP_HID);
            panel.run_for(500 * ms);

            THEN("the new one's mailbox works") {
                REQUIRE(panel.read_host(MAD_HOST_REG_ID) == MAD_HOST_ID_VALUE);
            }
        }

        WHEN("it is swapped while it reads its own registers") {
            panel.bench.slow_address = 0x60;
            panel.show(own_handle, 0x60, MAD_OPCODE_READ, 1);
            panel.run_for(1 * ms);
            REQUIRE(panel.bench.held_back);
            mad_bridge_set_card_present(panel.bench.bridge.get(),
                                        {panel.bench.now}, false);
            panel.bench.answer_now();
            panel.bench.plug_in(controller_id, MAD_CAP_HID);
            panel.run_for(500 * ms);

            THEN("the new one's first command is not taken for that one") {
                panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 1,
                           {10});
                panel.run_for(5 * ms);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_PENDING);
            }
        }

        WHEN("it is swapped for one that shows a command already") {
            mad_bridge_set_card_present(panel.bench.bridge.get(),
                                        {panel.bench.now}, false);
            panel.bench.plug_in(controller_id, MAD_CAP_HID);
            panel.reg(MAD_REG_MBOX_STATUS) = MAD_MAILBOX_PENDING;
            panel.reg(MAD_REG_MBOX_TARGET) = MAD_HOST_HANDLE;
            panel.reg(MAD_REG_MBOX_LENGTH) = 1;
            panel.reg(MAD_REG_MBOX_OPCODE) = MAD_OPCODE_READ;
            panel.run_for(500 * ms);

            THEN("it is carried out without an interrupt") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
            }
        }

        WHEN("the coordinator is lost, and nobody else is there") {
            panel.bench.events.clear();
            panel.bench.run_for(3 * second);
            panel.bench.sent.clear();

            THEN("it is told, and what needs a coordinator fails at once") {
                REQUIRE_FALSE(panel.bench.events.empty());
                REQUIRE(panel.bench.events.back()[0] == MAD_EVENT_HOST_STATUS);
                REQUIRE((panel.bench.events.back()[2] & MAD_HOST_CUT_OFF) != 0);
                panel.show(MAD_HOST_HANDLE, MAD_HOST_REG_RATE_REQUEST,
                           MAD_OPCODE_WRITE, 1, {960});
                panel.bench.run_for(5 * ms);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_NO_ANSWER);
                REQUIRE(commands_from(panel.bench, MAD_FRAME_REQUEST).empty());
            }

            THEN("it can still read the Host registers") {
                panel.show(MAD_HOST_HANDLE, MAD_HOST_REG_STATUS,
                           MAD_OPCODE_READ, 1);
                panel.bench.run_for(5 * ms);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
                REQUIRE((panel.reg(MAD_REG_MBOX_DATA_1) & MAD_HOST_CUT_OFF) !=
                        0);
            }
        }

        WHEN("it reads the first card, and then another one comes before it") {
            REQUIRE(panel.read_host(MAD_HOST_REG_CARD_HANDLE) == own_handle);
            mad_state &state = *panel.state;
            add_card(state, {{0x02, 0, 0, 0, 0, 3}}, 0x0043);
            std::swap(state.cards[0], state.cards[2]);
            panel.publish();

            THEN("the same card is still selected") {
                REQUIRE(panel.read_host(MAD_HOST_REG_CARD_HANDLE) ==
                        own_handle);
                REQUIRE(panel.read_host(MAD_HOST_REG_CARD_INDEX) == 2);
            }
        }

        WHEN("it is swapped while a command is on its way") {
            panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 1, {10});
            panel.run_for(5 * ms);
            mad_bridge_set_card_present(panel.bench.bridge.get(),
                                        {panel.bench.now}, false);
            panel.bench.plug_in(controller_id, MAD_CAP_HID);
            panel.run_for(500 * ms);

            THEN("the new one's mailbox works, without the old outcome") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_EMPTY);
                panel.reg(0x60) = 0x4321;
                panel.show(own_handle, 0x60, MAD_OPCODE_READ, 1);
                panel.run_for(5 * ms);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_SUCCESS);
                REQUIRE(panel.reg(MAD_REG_MBOX_DATA_1) == 0x4321);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A controller that changes something through the coordinator}
 * @WHEN{It reads the register before the change has taken effect}
 * @THEN{It reads what it has written}
 * @END_SCENARIO
 */
TEST_CASE("A controller reads what it has written") {
    GIVEN("a controller that has applied a route") {
        Panel panel;
        panel.write_host(MAD_HOST_REG_ROUTE_DEST,
                         {peer_handle, 3, own_handle, 1});
        (void)panel.answer(old_id);
        mad_state &state = *panel.state;
        const mad_state_route route{.dest = {peer_handle},
                                    .input = 3,
                                    .align_group = 0,
                                    .source = {own_handle},
                                    .delay_request_us = 0,
                                    .delay = 19,
                                    .refused = false};

        WHEN("the state does not have it yet") {
            THEN("it reads the new source, and that it is not in place") {
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_SOURCE) ==
                        own_handle);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_APPLY) ==
                        MAD_ROUTE_BUSY);
            }
        }

        WHEN("the state has it") {
            state.routes[state.route_count++] = route;
            panel.publish();

            THEN("it is in place, whatever happens to it later") {
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_APPLY) ==
                        MAD_ROUTE_DONE);
                state.route_count = 0;
                panel.publish();
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_APPLY) ==
                        MAD_ROUTE_DONE);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_SOURCE) == 0);
            }
        }

        WHEN("the state never has it") {
            panel.run_for(1900 * ms);
            const int before = panel.read_host(MAD_HOST_REG_ROUTE_APPLY);
            panel.run_for(100 * ms);

            THEN("it counts as refused after two seconds") {
                REQUIRE(before == MAD_ROUTE_BUSY);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_APPLY) ==
                        MAD_ROUTE_REFUSED);
                REQUIRE(panel.read_host(MAD_HOST_REG_ROUTE_SOURCE) == 0);
            }
        }

        WHEN("it asks for a size and a delay, and then for another source") {
            panel.write_host(MAD_HOST_REG_SIZE_REQUEST, {2, 0, 500});
            (void)panel.answer(old_id);
            REQUIRE(panel.read_host(MAD_HOST_REG_SIZE_REQUEST) == 2);
            REQUIRE(panel.read_host(MAD_HOST_REG_DELAY_REQUEST) == 500);
            panel.write_host(MAD_HOST_REG_ROUTE_SOURCE, {peer_handle, 1});
            (void)panel.answer(old_id);

            THEN("neither request applies to the new source") {
                REQUIRE(panel.read_host(MAD_HOST_REG_SIZE_REQUEST) == 0);
                REQUIRE(panel.read_host(MAD_HOST_REG_DELAY_REQUEST) == 0);
            }
        }
    }

    GIVEN("a controller that has asked for a rate") {
        Panel panel;
        panel.write_host(MAD_HOST_REG_RATE_REQUEST, {960});

        WHEN("the coordinator refuses") {
            (void)panel.answer(old_id, {.result = MAD_RESULT_REFUSED});

            THEN("it reads the old request") {
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_REFUSED);
                REQUIRE(panel.read_host(MAD_HOST_REG_RATE_REQUEST) == 0);
            }
        }

        WHEN("it asks for the old one again before that has taken effect") {
            (void)panel.answer(old_id);
            panel.write_host(MAD_HOST_REG_RATE_REQUEST, {0});
            (void)panel.answer(old_id);
            REQUIRE(panel.read_host(MAD_HOST_REG_RATE_REQUEST) == 0);
            panel.state->rate_request = 960;
            panel.publish();

            THEN("it does not read the one in between") {
                REQUIRE(panel.read_host(MAD_HOST_REG_RATE_REQUEST) == 0);
            }
        }

        WHEN("another controller changes it after it has taken effect") {
            (void)panel.answer(old_id);
            panel.state->rate_request = 960;
            panel.publish();
            panel.state->rate_request = 480;
            panel.publish();

            THEN("it reads the new one") {
                REQUIRE(panel.read_host(MAD_HOST_REG_RATE_REQUEST) == 480);
            }
        }
    }

    GIVEN("a controller that has written many values, none in effect yet") {
        Panel panel;
        const std::uint64_t began = panel.bench.now;
        for (std::uint16_t input = 0; input < 14; ++input) {
            const std::uint16_t number = input + 1U;
            panel.write_host(MAD_HOST_REG_ROUTE_INPUT, {number});
            panel.write_host(MAD_HOST_REG_DELAY_REQUEST, {500, 0, 7});
            (void)panel.answer(old_id);
        }
        REQUIRE(panel.bench.now < began + second);
        REQUIRE(panel.bench.bridge->controller.written_count == 28);

        WHEN("it shows another command") {
            panel.write_host(MAD_HOST_REG_ROUTE_INPUT, {15});

            THEN("that waits until there is room") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_PENDING);
                panel.run_for(2 * second);
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
            }
        }
    }

    GIVEN("a controller that is slow to show its command") {
        Panel panel;
        Bench &bench = panel.bench;
        bench.registers[0x60 / 2] = 0x5678;
        bench.slow_address = MAD_REG_MBOX_STATUS;
        panel.show(MAD_HOST_HANDLE, MAD_HOST_REG_ID, MAD_OPCODE_READ, 1);
        bench.run_for(5 * ms);
        REQUIRE(bench.held_back.has_value());

        WHEN("another bridge reads one of its registers meanwhile") {
            mad_command read{};
            read.target.value = own_handle;
            read.address = 0x60;
            read.opcode = MAD_OPCODE_READ;
            read.count = 1;
            send(bench, read, peer_id, 1);
            bench.answer_now();
            bench.run_for(5 * ms);

            THEN("both get what they asked for") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_DATA_1) == MAD_HOST_ID_VALUE);
                const Frame reply =
                    commands_from(bench, MAD_FRAME_REPLY).back();
                REQUIRE(reply[17] == MAD_RESULT_SUCCESS);
                REQUIRE(reply[22] == 0x56);
                REQUIRE(reply[23] == 0x78);
            }
        }
    }

    GIVEN("a controller whose bridge has no link") {
        Panel panel;
        mad_bridge_set_link(panel.bench.bridge.get(), {panel.bench.now}, false);

        WHEN("it writes to another card") {
            panel.show(peer_handle, MAD_REG_GAIN_L, MAD_OPCODE_WRITE, 1, {77});
            panel.bench.run_for(5 * ms);

            THEN("it hears at once that there is no answer") {
                REQUIRE(panel.reg(MAD_REG_MBOX_STATUS) == MAD_MAILBOX_COMPLETE);
                REQUIRE(panel.reg(MAD_REG_MBOX_RESULT) == MAD_RESULT_NO_ANSWER);
            }
        }
    }

    GIVEN("a controller that has enabled a card") {
        Panel panel;
        panel.show(peer_handle, MAD_REG_CONTROL, MAD_OPCODE_WRITE, 1,
                   {MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE});
        panel.run_for(5 * ms);
        (void)panel.answer(old_id);

        WHEN("it reads CONTROL before the card has been told") {
            panel.show(peer_handle, MAD_REG_CONTROL, MAD_OPCODE_READ, 1);
            panel.run_for(5 * ms);
            (void)panel.answer(peer_id, {.result = MAD_RESULT_SUCCESS,
                                         .count = 1,
                                         .values = {MAD_CONTROL_MUTE}});

            THEN("ENABLE is set, and the Host's mute is as it was") {
                REQUIRE(panel.reg(MAD_REG_MBOX_DATA_1) ==
                        (MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE));
                panel.show(peer_handle, MAD_REG_CONTROL, MAD_OPCODE_READ, 1);
                panel.run_for(5 * ms);
                (void)panel.answer(
                    peer_id,
                    {.result = MAD_RESULT_SUCCESS, .count = 1, .values = {0}});
                REQUIRE(panel.reg(MAD_REG_MBOX_DATA_1) == MAD_CONTROL_ENABLE);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
