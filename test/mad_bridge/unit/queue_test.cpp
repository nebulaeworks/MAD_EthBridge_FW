/**
 * @file
 * @test
 * Commands from controllers that write CONTROL or INPUT_ENABLE, which go
 * through the coordinator.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_queue Queue
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of every card. */
constexpr std::uint16_t card_id = 0x0042;

/** The handle of the first card. */
constexpr std::uint16_t first_handle = 0x0701;

/** A command that a bridge has received. */
struct Received {
    /** Which bridge, counted from 0. */
    std::size_t bridge;

    /** The command. */
    mad_command command;

    /** When, in nanoseconds. */
    std::uint64_t at;

    /** The sample rate in use at that time. */
    std::uint16_t rate;
};

/**
 * A bridge that coordinates two others, which carry out its commands.
 */
struct System {
    /** The coordinator. */
    Bench bench;

    /** The messages of the other two bridges. */
    std::array<mad_bridge_message, 2> peers{};

    /** The handle of the controller that write() stands for. */
    std::uint16_t controller{first_handle};

    /** Whether each of them answers commands. */
    std::array<bool, 2> answers{true, true};

    /** The commands that they have received. */
    std::vector<Received> received;

    /** The state in effect. */
    const mad_state &state{bench.bridge->store.current};

    /**
     * Has the bridge take over from another coordinator.
     *
     * @param host_status The HOST_STATUS in the state that it takes over.
     * @param rate The sample rate in it, in units of 100 Hz.
     */
    explicit System(std::uint16_t host_status = MAD_HOST_STARTUP_COMPLETE,
                    std::uint16_t rate = 960) {
        const auto old = make_state({5, 1, old_id}, 0);
        old->host_status = host_status;
        old->defaults_apply = true;
        old->rate = rate;
        for (std::size_t i = 0; i < peers.size(); ++i) {
            mad_bridge_message &peer = peers.at(i);
            peer.sender.id = {
                {0x02, 0, 0, 0, 0, static_cast<std::uint8_t>(2 + i)}};
            peer.sender.has_card = true;
            peer.follows = old_id;
            peer.card.id = card_id;
            peer.card.contract = MAD_VERSION_CODE(2, 0, 0);
            peer.card.caps = MAD_CAP_AUDIO_SINK;
            peer.card.rates = MAD_RATE_48000 | MAD_RATE_96000;
            peer.status = MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
            peer.abilities.capacity = MAD_CAPACITY;
            peer.abilities.rates = MAD_RATE_48000 | MAD_RATE_96000;
            peer.settings.enable = 1;
            add_card(*old, peer.sender.id, card_id);
        }
        bench.hear_coordinator(*old);
        bench.run_for(755 * ms);
        for (int i = 0; !mad_bridge_is_coordinator(bench.bridge.get()); ++i) {
            REQUIRE(i < 2000);
            hear();
            bench.run_for(1 * ms);
        }
        for (mad_bridge_message &peer : peers) {
            peer.follows = own_id;
        }
        run_for(1 * second);
        REQUIRE(state.defaults_apply);
        REQUIRE(state.rate == rate);
        received.clear();
    }

    /** Delivers a BRIDGE message from each of the other bridges. */
    void hear() {
        for (const mad_bridge_message &peer : peers) {
            Frame frame(MAD_BRIDGE_FRAME_SIZE);
            mad_write_bridge_frame(&peer, frame.data());
            bench.deliver(frame);
        }
    }

    /**
     * Has the bridge that a frame is for carry out the command in it.
     *
     * @param frame The frame.
     */
    void take_command(const Frame &frame) {
        const std::size_t at = frame[5] - 2U;
        mad_command command;
        REQUIRE(mad_read_command(
            frame.data() + MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE,
            frame.size() - MAD_ETHERNET_HEADER_SIZE - MAD_CONTROL_HEADER_SIZE,
            &command));
        received.push_back({at, command, bench.now, state.rate});
        if (!answers.at(at)) {
            return;
        }
        mad_bridge_message &peer = peers.at(at);
        for (std::size_t i = 0; i < command.count; ++i) {
            std::uint16_t *setting = mad_setting_at(
                &peer.settings,
                static_cast<std::uint8_t>(command.address + 2 * i));
            if (setting != nullptr) {
                *setting = command.values[i];
            }
        }
        const mad_command_reply reply{};
        Frame answer(MAD_CONTROL_FRAME_MAX);
        answer.resize(mad_write_command_reply_frame(
            &reply, peer.sender.id, own_id, request_id(frame), answer.data()));
        bench.deliver(answer);
    }

    /**
     * Lets time pass, with a BRIDGE message from each bridge every 100 ms.
     *
     * @param duration How long, in nanoseconds.
     */
    void run_for(std::uint64_t duration) {
        const std::uint64_t end = bench.now + duration;
        while (bench.now < end) {
            hear();
            for (int i = 0; i < 100; ++i) {
                const auto commands = commands_from(bench, MAD_FRAME_REQUEST);
                bench.sent.clear();
                for (const Frame &frame : commands) {
                    take_command(frame);
                }
                bench.run_for(1 * ms);
            }
        }
    }

    /**
     * Sends a command that writes to a card, as if from the first bridge's
     * controller.
     *
     * @param card Which card, counted from 0.
     * @param address The register.
     * @param value What to write.
     * @return The result.
     */
    int write(std::size_t card, std::uint8_t address, std::uint16_t value) {
        return write_to(static_cast<std::uint16_t>(first_handle + card),
                        address, value);
    }

    /**
     * Sends a command that writes to a card or to the Host, as if from the
     * first bridge's controller.
     *
     * @param handle The handle of the card, or that of the Host.
     * @param address The register.
     * @param value What to write.
     * @return The result.
     */
    int write_to(std::uint16_t handle, std::uint8_t address,
                 std::uint16_t value) {
        static std::uint16_t id = 0;
        mad_command command{};
        command.controller.value = controller;
        command.target.value = handle;
        command.address = address;
        command.opcode = MAD_OPCODE_WRITE;
        command.count = 1;
        command.values[0] = value;
        send(bench, command, peer_id, ++id);
        const int result = last_result(bench);
        bench.sent.erase(bench.sent.begin(), bench.sent.end() - 1);
        return result;
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with two cards that the default setup has enabled}
 * @WHEN{A controller enables or disables a card, or sets its inputs}
 * @THEN{The card's bridge gets the command as soon as the shared state allows
 * it, in the order in which it was accepted}
 * @END_SCENARIO
 */
TEST_CASE("Enabling a card goes through the coordinator") {
    GIVEN("a coordinator for which the default setup is in charge") {
        System system;

        WHEN("a card is disabled") {
            REQUIRE(system.write(1, MAD_REG_CONTROL, 0) == MAD_RESULT_SUCCESS);
            system.run_for(100 * ms);
            const bool was_early = !system.received.empty();
            system.run_for(500 * ms);

            THEN("the default setup ends first, so that it stays disabled") {
                REQUIRE_FALSE(was_early);
                REQUIRE_FALSE(system.state.defaults_apply);
                REQUIRE(system.state.is_chosen);
                REQUIRE(system.received.size() == 1);
                REQUIRE(system.received[0].bridge == 1);
                REQUIRE(system.peers[1].settings.enable == 0);
                system.run_for(1 * second);
                REQUIRE(system.received.size() == 1);
            }

            THEN("the next change is no change to the state") {
                const std::uint32_t change = system.state.version.change;
                REQUIRE(system.write(1, MAD_REG_CONTROL, 1) ==
                        MAD_RESULT_SUCCESS);
                system.run_for(500 * ms);
                REQUIRE(system.received.size() == 2);
                REQUIRE(system.state.version.change == change);
            }
        }

        WHEN("another coordinator gives an order") {
            system.controller = 0;
            const int result = system.write(1, MAD_REG_CONTROL, 0);
            system.run_for(500 * ms);

            THEN("it is not taken for a user's choice") {
                REQUIRE(result == MAD_RESULT_NO_ANSWER);
                REQUIRE(system.state.defaults_apply);
                REQUIRE(system.received.empty());
            }
        }

        WHEN("a card that is enabled is enabled again, and muted") {
            const std::uint64_t written = system.bench.now;
            REQUIRE(system.write(1, MAD_REG_CONTROL,
                                 MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE) ==
                    MAD_RESULT_SUCCESS);
            system.run_for(100 * ms);

            THEN("it gets the command at once, but the default setup goes on") {
                REQUIRE(system.received.size() == 1);
                REQUIRE(system.received[0].at <= written + 2 * ms);
                REQUIRE(system.state.defaults_apply);
            }
        }

        WHEN("a lower rate is asked for") {
            REQUIRE(system.write_to(MAD_HOST_HANDLE, MAD_HOST_REG_RATE_REQUEST,
                                    480) == MAD_RESULT_SUCCESS);
            system.run_for(200 * ms);

            THEN("it is used until it is no longer asked for") {
                REQUIRE(system.state.rate == 480);
                system.run_for(1 * second);
                REQUIRE(system.write_to(MAD_HOST_HANDLE,
                                        MAD_HOST_REG_RATE_REQUEST,
                                        0) == MAD_RESULT_SUCCESS);
                system.run_for(200 * ms);
                REQUIRE(system.state.rate == 960);
            }

            THEN("turning the system off ends the change") {
                REQUIRE((system.state.host_status & MAD_HOST_RATE_CHANGING) !=
                        0);
                REQUIRE(system.write_to(MAD_HOST_HANDLE, MAD_HOST_REG_POWER_OFF,
                                        1) == MAD_RESULT_SUCCESS);
                system.run_for(200 * ms);
                REQUIRE_FALSE(system.state.on);
                REQUIRE((system.state.host_status & MAD_HOST_RATE_CHANGING) ==
                        0);
            }
        }

        WHEN("a card gets several commands, and another one does not answer") {
            system.answers[0] = false;
            REQUIRE(system.write(0, MAD_REG_CONTROL, 0) == MAD_RESULT_SUCCESS);
            for (const std::uint16_t inputs : {1, 2, 3}) {
                REQUIRE(system.write(1, MAD_REG_INPUT_ENABLE, inputs) ==
                        MAD_RESULT_SUCCESS);
            }
            system.run_for(1 * second);

            THEN("they arrive in order, and the other card is tried again") {
                std::vector<std::uint16_t> values;
                for (const Received &each : system.received) {
                    if (each.bridge == 1) {
                        values.push_back(each.command.values[0]);
                    }
                }
                REQUIRE(values == std::vector<std::uint16_t>{1, 2, 3});
                system.answers[0] = true;
                system.run_for(1 * second);
                REQUIRE(system.peers[0].settings.enable == 0);
                REQUIRE(
                    system.bench.bridge->coordination.coordinator.queue.count ==
                    0);
            }

            THEN("they are dropped if the card is taken out") {
                system.peers[0].sender.has_card = false;
                system.run_for(1 * second);
                REQUIRE(
                    system.bench.bridge->coordination.coordinator.queue.count ==
                    0);
            }
        }

        WHEN("more commands arrive than there is room for") {
            for (std::size_t i = 0; i < MAD_QUEUE_MAX; ++i) {
                REQUIRE(system.write(1, MAD_REG_INPUT_ENABLE,
                                     static_cast<std::uint16_t>(i + 1)) ==
                        MAD_RESULT_SUCCESS);
            }

            THEN("the last one fails") {
                REQUIRE(system.write(1, MAD_REG_INPUT_ENABLE, 1) ==
                        MAD_RESULT_NO_ANSWER);
            }
        }

        WHEN("a card can't be enabled") {
            THEN("that is refused if its version is not supported") {
                system.peers[1].card.contract = MAD_VERSION_CODE(3, 0, 0);
                system.run_for(500 * ms);
                REQUIRE(system.write(1, MAD_REG_CONTROL, 1) ==
                        MAD_RESULT_REFUSED);
            }

            THEN("there is no answer if it is not there") {
                system.peers[1].sender.has_card = false;
                system.run_for(500 * ms);
                REQUIRE(system.write(1, MAD_REG_CONTROL, 1) ==
                        MAD_RESULT_NO_ANSWER);
            }
        }
    }

    GIVEN("a disabled card that can't use the sample rate") {
        System system;
        REQUIRE(system.write(1, MAD_REG_CONTROL, 0) == MAD_RESULT_SUCCESS);
        system.run_for(500 * ms);
        system.peers[1].card.rates = MAD_RATE_48000;
        system.run_for(500 * ms);
        REQUIRE(system.state.rate == 960);
        system.received.clear();

        WHEN("it is enabled") {
            REQUIRE(system.write(1, MAD_REG_CONTROL, 1) == MAD_RESULT_SUCCESS);
            system.run_for(1 * second);

            THEN("the rate changes first") {
                REQUIRE(system.state.rate == 480);
                REQUIRE(system.received.size() == 1);
                REQUIRE(system.received[0].rate == 480);
            }
        }

        WHEN("it is enabled and disabled while another change is under way") {
            REQUIRE(system.write_to(MAD_HOST_HANDLE, MAD_HOST_REG_NETWORK_TIME,
                                    50) == MAD_RESULT_SUCCESS);
            REQUIRE(system.bench.bridge->store.next_waiting);
            REQUIRE(system.write(1, MAD_REG_CONTROL, 1) == MAD_RESULT_SUCCESS);
            REQUIRE(system.write(1, MAD_REG_CONTROL, 0) == MAD_RESULT_SUCCESS);
            system.run_for(500 * ms);

            THEN("the rate stays, because the last command counts") {
                REQUIRE(system.state.rate == 960);
            }
        }

        WHEN("the other card is enabled, and does not answer") {
            system.answers[0] = false;
            REQUIRE(system.write(0, MAD_REG_CONTROL, 1) == MAD_RESULT_SUCCESS);
            system.run_for(500 * ms);

            THEN("the rate stays, because that one can use it") {
                REQUIRE(system.state.rate == 960);
            }
        }
    }

    GIVEN("a coordinator that has not completed startup") {
        System system(0);

        WHEN("a controller changes whether a card is enabled") {
            const int result = system.write(1, MAD_REG_CONTROL, 0);

            THEN("it is refused, because it would end the default setup") {
                REQUIRE(result == MAD_RESULT_REFUSED);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
