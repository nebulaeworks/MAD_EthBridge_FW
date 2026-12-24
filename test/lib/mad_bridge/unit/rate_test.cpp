/**
 * @file
 * @test
 * The sample rate that a user has asked for. Nothing can ask for one yet, so
 * the bridge takes over a state in which that has happened.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_rate Rate
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of the other bridge's card. */
constexpr std::uint16_t card_id = 0x0042;

/** Rates up to 96 kHz, in the family of 48 kHz. */
constexpr std::uint16_t up_to_96 = MAD_RATE_48000 | MAD_RATE_96000;

/** Rates up to 192 kHz, in the family of 48 kHz. */
constexpr std::uint16_t up_to_192 = up_to_96 | MAD_RATE_192000;

/**
 * Delivers a BRIDGE message from a bridge whose card is enabled.
 *
 * @param bench The bridge under test.
 * @param follows Which coordinator it follows.
 * @param rates The rates that its card supports.
 * @param from Who sends it.
 */
void hear_enabled(Bench &bench, mad_bridge_id follows, std::uint16_t rates,
                  mad_bridge_id from = peer_id) {
    mad_bridge_message message{};
    message.sender = {from, true, false, false, false};
    message.follows = follows;
    message.card.id = card_id;
    message.card.contract = MAD_VERSION_CODE(2, 0, 0);
    message.card.caps = MAD_CAP_AUDIO_SINK;
    message.card.rates = rates;
    message.status = MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
    message.abilities.capacity = MAD_CAPACITY;
    message.abilities.rates = up_to_192;
    message.settings.enable = 1;
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    bench.deliver(frame);
}

/**
 * Has the bridge take over a chosen state in which a user has asked for a
 * rate, and run it for two seconds.
 *
 * @param bench The bridge under test.
 * @param in_use The rate in use, in units of 100 Hz.
 * @param request The rate that the user has asked for.
 * @param rates The rates that the other bridge's card supports.
 */
void take_over(Bench &bench, std::uint16_t in_use, std::uint16_t request,
               std::uint16_t rates) {
    const auto state = make_state({5, 1, old_id}, 111);
    state->is_chosen = true;
    state->rate = in_use;
    state->rate_request = request;
    add_card(*state, peer_id, card_id);
    bench.hear_coordinator(*state);
    bench.run_for(755 * ms);
    for (int i = 0; !mad_bridge_is_coordinator(bench.bridge.get()); ++i) {
        REQUIRE(i < 2000);
        hear_enabled(bench, old_id, rates);
        bench.run_for(1 * ms);
    }
    for (int i = 0; i < 4; ++i) {
        hear_enabled(bench, own_id, rates);
        bench.run_for(500 * ms);
    }
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A state in which a user has asked for a sample rate}
 * @WHEN{The rate has to change}
 * @THEN{The one asked for is used if every card can, and otherwise the highest
 * common one, which HOST_STATUS shows}
 * @END_SCENARIO
 */
TEST_CASE("The sample rate that a user asked for is used if possible") {
    GIVEN("a user who has asked for 48 kHz, and a rate no card supports") {
        Bench bench;

        WHEN("the card supports 48 kHz and more") {
            take_over(bench, 1920, 480, up_to_96);

            THEN("48 kHz is used, though it is not the highest") {
                REQUIRE(bench.held().rate == 480);
                REQUIRE((bench.held().host_status & MAD_HOST_RATE_NOT_USED) ==
                        0);
            }
        }
    }

    GIVEN("a user who has asked for 192 kHz") {
        Bench bench;

        WHEN("the card supports it") {
            take_over(bench, 1920, 1920, up_to_192);

            THEN("it is used") {
                REQUIRE(bench.held().rate == 1920);
                REQUIRE((bench.held().host_status & MAD_HOST_RATE_NOT_USED) ==
                        0);
            }
        }

        WHEN("the card only goes up to 96 kHz") {
            take_over(bench, 1920, 1920, up_to_96);

            THEN("96 kHz is used, and HOST_STATUS says why") {
                REQUIRE(bench.held().rate == 960);
                REQUIRE(bench.held().rate_request == 1920);
                REQUIRE((bench.held().host_status & MAD_HOST_RATE_NOT_USED) !=
                        0);
                REQUIRE((bench.held().host_status & MAD_HOST_RATE_CHANGING) ==
                        0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A chosen setup that runs at 96 kHz}
 * @WHEN{A card joins that only supports 48 kHz, and is still enabled from
 * another system}
 * @THEN{The rate stays as it is, because the card is about to be disabled}
 * @END_SCENARIO
 */
TEST_CASE("A new card does not change the rate of a chosen setup") {
    GIVEN("a chosen setup that runs at 96 kHz") {
        Bench bench;
        take_over(bench, 960, 0, up_to_96);
        REQUIRE(bench.held().rate == 960);

        WHEN("an enabled card joins that only supports 48 kHz") {
            const mad_bridge_id other{{0x02, 0, 0, 0, 0, 7}};
            for (int i = 0; i < 50; ++i) {
                hear_enabled(bench, own_id, up_to_96);
                // Its settings only change once it has carried out a command.
                if (commands_from(bench, MAD_FRAME_REQUEST).empty()) {
                    hear_enabled(bench, own_id, MAD_RATE_48000, other);
                }
                bench.run_for(10 * ms);
                REQUIRE(bench.held().rate == 960);
            }

            THEN("it is listed, and told to stop") {
                REQUIRE(bench.held().card_count == 2);
                REQUIRE_FALSE(commands_from(bench, MAD_FRAME_REQUEST).empty());
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
