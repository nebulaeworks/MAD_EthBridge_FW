/**
 * @file
 * @test
 * Turning the whole system off and on.
 */

#include <cstdint>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_power Power
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of the bridge's own card. */
constexpr std::uint16_t card_id = 0x0042;

/**
 * Makes a command that writes one Host register.
 *
 * @param address The register.
 * @param value What to write.
 * @return The command.
 */
mad_command make_write(mad_host_register address, std::uint16_t value) {
    mad_command command{};
    command.target.value = MAD_HOST_HANDLE;
    command.address = address;
    command.opcode = MAD_OPCODE_WRITE;
    command.count = 1;
    command.values[0] = value;
    return command;
}

/**
 * Lets time pass, while another bridge without a card can be heard. Both of
 * them are synchronised.
 *
 * @param bench The bridge under test.
 * @param duration How long, in nanoseconds.
 */
void run_with_peer(Bench &bench, std::uint64_t duration) {
    const std::uint64_t end = bench.now + duration;
    while (bench.now < end) {
        mad_bridge_set_clock(bench.bridge.get(), {bench.now}, {bench.now},
                             true);
        mad_bridge_message message{};
        message.sender = {peer_id, false, true, false, false};
        message.follows = own_id;
        message.synchronised = true;
        message.held = bench.held().version;
        message.abilities.capacity = MAD_CAPACITY;
        Frame frame(MAD_BRIDGE_FRAME_SIZE);
        mad_write_bridge_frame(&message, frame.data());
        bench.deliver(frame);
        bench.run_for(100 * ms);
    }
}

/**
 * Lets time pass, while the coordinator goes on announcing itself.
 *
 * @param bench The bridge under test.
 * @param state The coordinator's state.
 * @param duration How long, in nanoseconds.
 */
void run_with_coordinator(Bench &bench, const mad_state &state,
                          std::uint64_t duration) {
    const std::uint64_t end = bench.now + duration;
    while (bench.now < end) {
        bench.hear_announcement(state);
        bench.run_for(50 * ms);
    }
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with a card}
 * @WHEN{The system is turned off, and on again}
 * @THEN{It begins from nothing, once the card has been off}
 * @END_SCENARIO
 */
TEST_CASE("A coordinator turns the system off and on") {
    GIVEN("a coordinator whose card has been turned down by a user") {
        Bench bench;
        bench.plug_in(card_id, MAD_CAP_AUDIO_SINK);
        run_with_peer(bench, 10 * second);
        const mad_bridge &bridge = *bench.bridge;
        const mad_state &state = bridge.store.current;
        REQUIRE(mad_bridge_is_coordinator(&bridge));
        REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) != 0);
        REQUIRE(state.card_count == 1);
        const std::uint16_t gain = 0x1000;
        mad_card_write(&bench.bridge->card, MAD_REG_GAIN_L, &gain, 1);
        send(bench, make_write(MAD_HOST_REG_NETWORK_TIME, 50), peer_id, 1);
        send(bench, make_write(MAD_HOST_REG_RATE_REQUEST, 480), peer_id, 2);
        run_with_peer(bench, 1 * second);
        REQUIRE(bridge.card.phase == MAD_CARD_RUNNING);
        REQUIRE(state.rate_request == 480);

        WHEN("anything but 1 is written") {
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 2), peer_id, 3);
            run_with_peer(bench, 1 * second);

            THEN("it stays on") { REQUIRE(state.on); }
        }

        WHEN("POWER_ON is written while it is on") {
            const std::uint32_t change = state.version.change;
            send(bench, make_write(MAD_HOST_REG_POWER_ON, 1), peer_id, 3);
            run_with_peer(bench, 1 * second);

            THEN("nothing changes") {
                REQUIRE(last_result(bench) == MAD_RESULT_SUCCESS);
                REQUIRE(state.version.change == change);
                REQUIRE_FALSE(bridge.coordination.coordinator.power_on_due);
            }
        }

        WHEN("it is turned off") {
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 1), peer_id, 3);
            run_with_peer(bench, 10 * second);

            THEN("the card is off, but still listed") {
                REQUIRE_FALSE(state.on);
                REQUIRE(bridge.card.phase == MAD_CARD_OFF);
                REQUIRE(state.card_count == 1);
                REQUIRE(state.cards[0].present);
                REQUIRE_FALSE(state.cards[0].ready);
            }

            THEN("it stays off if only the coordinator changes") {
                bench.run_for(5 * second);
                REQUIRE_FALSE(state.on);
            }

            THEN("it can be turned on, with nothing left from before") {
                send(bench, make_write(MAD_HOST_REG_POWER_ON, 1), peer_id, 4);
                REQUIRE(bridge.store.next_waiting);
                REQUIRE(bridge.store.next.on);
                run_with_peer(bench, 1 * second);
                REQUIRE(state.on);
                REQUIRE(state.is_chosen);
                REQUIRE_FALSE(state.is_new);
                REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) == 0);
                REQUIRE(state.rate_request == 0);
                REQUIRE(state.network_time_us == 0);
                run_with_peer(bench, 5 * second);
                REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) != 0);
                REQUIRE(state.defaults_apply);
                REQUIRE(bridge.card.phase == MAD_CARD_RUNNING);
                REQUIRE(bridge.card.own.values.gain_left == 0);
                REQUIRE(bridge.card.own.values.enable == 1);
            }
        }

        WHEN("it is turned off, on and off at the same moment") {
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 1), peer_id, 3);
            send(bench, make_write(MAD_HOST_REG_POWER_ON, 1), peer_id, 4);
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 1), peer_id, 5);
            run_with_peer(bench, 8 * second);

            THEN("it stays off") { REQUIRE_FALSE(state.on); }
        }

        WHEN("it is turned off and on while another change waits") {
            const std::uint16_t restarts = bridge.card.restarts;
            send(bench, make_write(MAD_HOST_REG_NETWORK_TIME, 60), peer_id, 3);
            REQUIRE(bridge.store.next_waiting);
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 1), peer_id, 4);
            send(bench, make_write(MAD_HOST_REG_POWER_ON, 1), peer_id, 5);
            run_with_peer(bench, 8 * second);

            THEN("the card has been off in between") {
                REQUIRE(state.on);
                REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) != 0);
                REQUIRE(bridge.card.restarts != restarts);
                REQUIRE(bridge.card.own.values.gain_left == 0);
            }
        }
    }

    GIVEN("a coordinator that is still starting") {
        Bench bench;
        const mad_state &state = bench.bridge->store.current;
        run_with_peer(bench, 2500 * ms);
        REQUIRE(state.on);
        REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) == 0);

        WHEN("the system is turned off") {
            send(bench, make_write(MAD_HOST_REG_POWER_OFF, 1), peer_id, 1);
            run_with_peer(bench, 15 * second);

            THEN("startup is not completed while it is off") {
                REQUIRE_FALSE(state.on);
                REQUIRE((state.host_status & MAD_HOST_STARTUP_COMPLETE) == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system that is off}
 * @WHEN{A bridge starts}
 * @THEN{It turns the system on only if its power has just been connected}
 * @END_SCENARIO
 */
TEST_CASE("Connecting a bridge's power turns the system on") {
    const auto state = make_state({5, 1, old_id}, 0);
    state->on = false;

    GIVEN("a bridge that has crashed") {
        Bench bench;
        bench.plug_in(card_id, MAD_CAP_AUDIO_SINK);
        bench.run_for(500 * ms);
        REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);

        WHEN("it hears that the system is off") {
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 2 * second);

            THEN("it turns its card off as well") {
                REQUIRE(bench.bridge->card.phase == MAD_CARD_OFF);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).empty());
            }
        }
    }

    GIVEN("a bridge whose power has just been connected") {
        Bench bench(MAD_CAPACITY, true);
        bench.plug_in(card_id, MAD_CAP_AUDIO_SINK);
        bench.run_for(500 * ms);
        bench.hear_coordinator(*state);
        run_with_coordinator(bench, *state, 50 * ms);

        WHEN("it hears that the system is off") {
            const auto sent = commands_from(bench, MAD_FRAME_REQUEST);

            THEN("it asks the coordinator to turn it on") {
                REQUIRE_FALSE(sent.empty());
                mad_command command;
                REQUIRE(
                    mad_read_command(sent[0].data() + MAD_ETHERNET_HEADER_SIZE +
                                         MAD_CONTROL_HEADER_SIZE,
                                     sent[0].size() - MAD_ETHERNET_HEADER_SIZE -
                                         MAD_CONTROL_HEADER_SIZE,
                                     &command));
                REQUIRE(command.target.value == MAD_HOST_HANDLE);
                REQUIRE(command.address == MAD_HOST_REG_POWER_ON);
                REQUIRE(command.values[0] == 1);
                REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);
            }

            THEN("it asks again as long as that has not happened") {
                const mad_command_reply success{};
                Frame reply(MAD_CONTROL_FRAME_MAX);
                reply.resize(mad_write_command_reply_frame(
                    &success, old_id, own_id, request_id(sent.back()),
                    reply.data()));
                bench.deliver(reply);
                run_with_coordinator(bench, *state, 300 * ms);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).size() ==
                        sent.size());
                run_with_coordinator(bench, *state, 1 * second);
                const auto all = commands_from(bench, MAD_FRAME_REQUEST);
                REQUIRE(request_id(all.front()) != request_id(all.back()));
                REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);
            }
        }

        WHEN("the system is turned on, and off again while it starts") {
            ++state->version.change;
            state->on = true;
            state->host_status = 0;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 1 * second);
            bench.sent.clear();
            ++state->version.change;
            state->on = false;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 2 * second);

            THEN("it stays off") {
                REQUIRE(bench.bridge->card.phase == MAD_CARD_OFF);
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).empty());
            }
        }

        WHEN("the system is turned on, but a coordinator that is off wins") {
            ++state->version.change;
            state->on = true;
            state->host_status = 0;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 500 * ms);
            bench.sent.clear();
            ++state->version.generation;
            state->on = false;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 500 * ms);

            THEN("it asks again, and its card stays on") {
                REQUIRE_FALSE(commands_from(bench, MAD_FRAME_REQUEST).empty());
                REQUIRE(bench.bridge->card.phase == MAD_CARD_RUNNING);
            }
        }

        WHEN("the system has completed startup, and is then off elsewhere") {
            ++state->version.change;
            state->on = true;
            state->host_status = MAD_HOST_STARTUP_COMPLETE;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 500 * ms);
            bench.sent.clear();
            ++state->version.generation;
            state->on = false;
            bench.hear_coordinator(*state);
            run_with_coordinator(bench, *state, 1 * second);

            THEN("it leaves it off") {
                REQUIRE(commands_from(bench, MAD_FRAME_REQUEST).empty());
                REQUIRE(bench.bridge->card.phase == MAD_CARD_OFF);
            }
        }

        WHEN("the coordinator is lost, and it takes over itself") {
            for (int i = 0;
                 !mad_bridge_is_coordinator(bench.bridge.get()) && i < 100;
                 ++i) {
                bench.hear_bridge(peer_id, {}, state->version);
                bench.run_for(50 * ms);
            }
            run_with_peer(bench, 1 * second);

            THEN("it turns the system on") {
                REQUIRE(mad_bridge_is_coordinator(bench.bridge.get()));
                REQUIRE(bench.bridge->store.current.on);
                run_with_peer(bench, 5 * second);
                REQUIRE_FALSE(bench.bridge->power.turns_on);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
