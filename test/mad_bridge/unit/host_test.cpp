/**
 * @file
 * @test
 * What controllers read from the Host registers.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "controller/host.h"
#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_host Host registers
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The handles of the three cards. The bridge's own is the first. */
constexpr std::uint16_t own_handle = 0x0701;
constexpr std::uint16_t gone_handle = 0x0702;
constexpr std::uint16_t last_handle = 0x0703;

/** The bridge of the last card. */
constexpr mad_bridge_id last_id{{0x02, 0, 0, 0, 0, 3}};

/**
 * Delivers a BRIDGE message from the bridge of the last card.
 *
 * @param bench The bridge under test.
 * @param hot_plug Whether the bridge supports hot-plugging.
 * @param is_enabled Whether the card is enabled.
 */
void hear_last(Bench &bench, bool hot_plug, bool is_enabled = true) {
    mad_bridge_message message{};
    message.sender = {last_id, true, true, false, false};
    message.follows = old_id;
    message.card.id = 3;
    message.card.contract = MAD_VERSION_CODE(2, 0, 0);
    message.status = MAD_STATUS_READY;
    message.settings.enable = is_enabled ? 1 : 0;
    message.abilities.hot_plug = hot_plug;
    message.abilities.capacity = MAD_CAPACITY;
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    bench.deliver(frame);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that holds a state with three cards, one of them absent}
 * @WHEN{A controller reads the Host registers}
 * @THEN{They say what is in the state, for whatever it has selected}
 * @END_SCENARIO
 */
TEST_CASE("The Host registers show the shared state") {
    GIVEN("a bridge that holds a state with three cards and three routes") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 40);
        state->rate = 960;
        state->rate_request = 1920;
        add_card(*state, own_id, 1);
        add_card(*state, peer_id, 2);
        add_card(*state, last_id, 3);
        state->cards[0].size_request = 2;
        state->cards[0].size_in_use = 2;
        state->cards[1].present = false;
        mad_state_card &last = state->cards[2];
        last.faults = 1U << 3U | 1U << 5U;
        last.card.caps = MAD_CAP_AUDIO_SINK;
        last.card.rates = MAD_RATE_48000 | MAD_RATE_96000;
        last.abilities.inputs = 9;
        last.abilities.rates = MAD_RATE_48000 | MAD_RATE_96000;
        state->route_count = 2;
        state->routes[0] = {.dest = {last_handle},
                            .input = 4,
                            .align_group = 7,
                            .source = {own_handle},
                            .delay_request_us = 250,
                            .delay = 25,
                            .refused = false};
        state->routes[1] = {.dest = {last_handle},
                            .input = 5,
                            .align_group = 0,
                            .source = {own_handle},
                            .delay_request_us = 0,
                            .delay = 0,
                            .refused = true};
        bench.hear_coordinator(*state);
        REQUIRE(bench.bridge->store.current.card_count == 3);

        mad_selection selection{};
        const auto read = [&](mad_host_register address) {
            const mad_controller_world world = bench.controller_world();
            return mad_host_read(&world, &selection, address);
        };
        const auto select = [&](std::uint16_t index) {
            const mad_controller_world world = bench.controller_world();
            return mad_host_select_card(&world, &selection, index);
        };

        WHEN("it reads what is about the whole system") {
            hear_last(bench, true);

            THEN("it matches the state") {
                REQUIRE(read(MAD_HOST_REG_ID) == MAD_HOST_ID_VALUE);
                REQUIRE(read(MAD_HOST_REG_VERSION) == 0);
                REQUIRE(read(MAD_HOST_REG_STATUS) == MAD_HOST_STARTUP_COMPLETE);
                REQUIRE(read(MAD_HOST_REG_RATE_REQUEST) == 1920);
                REQUIRE(read(MAD_HOST_REG_RATE_IN_USE) == 960);
                REQUIRE(read(MAD_HOST_REG_CONTRACT) ==
                        MAD_VERSION_CODE(2, 0, 0));
                REQUIRE(read(MAD_HOST_REG_SELF_HANDLE) == own_handle);
                REQUIRE(read(MAD_HOST_REG_CARD_COUNT) == 2);
                REQUIRE(read(MAD_HOST_REG_NETWORK_TIME) == 40);
                REQUIRE(read(MAD_HOST_REG_POWER_OFF) == 0);
                // 25 samples at 96 kHz are 260.4 us.
                REQUIRE(read(MAD_HOST_REG_T_LATENCY) == 261);
            }

            THEN("the common rates are those of the enabled audio card") {
                REQUIRE(read(MAD_HOST_REG_COMMON_RATES) ==
                        (MAD_RATE_48000 | MAD_RATE_96000));
            }

            THEN("48 kHz is common even if a card does not say so") {
                state->version.change = 2;
                last.card.rates = MAD_RATE_96000;
                bench.hear_coordinator(*state);
                REQUIRE(read(MAD_HOST_REG_COMMON_RATES) ==
                        (MAD_RATE_48000 | MAD_RATE_96000));
            }

            THEN("not every bridge supports hot-plugging") {
                REQUIRE(read(MAD_HOST_REG_T_FLAGS) ==
                        (MAD_TRANSPORT_ROUTABLE | MAD_TRANSPORT_ALIGNED));
            }
        }

        WHEN("no audio card is enabled") {
            hear_last(bench, true, false);

            THEN("48 kHz is the only common rate") {
                REQUIRE(read(MAD_HOST_REG_COMMON_RATES) == MAD_RATE_48000);
            }
        }

        WHEN("it selects cards") {
            THEN("it begins with the first one") {
                REQUIRE(read(MAD_HOST_REG_CARD_INDEX) == 0);
                REQUIRE(read(MAD_HOST_REG_CARD_HANDLE) == own_handle);
                REQUIRE(read(MAD_HOST_REG_CARD_FAULT) == 0);
            }

            THEN("absent cards are passed over") {
                REQUIRE(select(1));
                REQUIRE(read(MAD_HOST_REG_CARD_HANDLE) == last_handle);
                REQUIRE(read(MAD_HOST_REG_CARD_INDEX) == 1);
                REQUIRE(read(MAD_HOST_REG_T_INPUTS) == 9);
                REQUIRE(read(MAD_HOST_REG_T_RATES) ==
                        (MAD_RATE_48000 | MAD_RATE_96000));
                REQUIRE(read(MAD_HOST_REG_CARD_FAULT) == 3);
                REQUIRE_FALSE(select(2));
                REQUIRE(read(MAD_HOST_REG_CARD_HANDLE) == last_handle);
            }

            THEN("the same card stays selected when another one returns") {
                REQUIRE(select(1));
                state->version.change = 2;
                state->cards[1].present = true;
                bench.hear_coordinator(*state);
                REQUIRE(read(MAD_HOST_REG_CARD_HANDLE) == last_handle);
                REQUIRE(read(MAD_HOST_REG_CARD_INDEX) == 2);
            }

            THEN("a selected card that is removed has no handle") {
                selection.has_card = true;
                selection.card.value = gone_handle;
                REQUIRE(read(MAD_HOST_REG_CARD_HANDLE) == 0);
                REQUIRE(read(MAD_HOST_REG_CARD_INDEX) == 0xFFFF);
            }
        }

        WHEN("it selects inputs") {
            selection.route_dest.value = last_handle;
            selection.route_input = 4;

            THEN("it can read everything about one with a route") {
                REQUIRE(read(MAD_HOST_REG_ROUTE_DEST) == last_handle);
                REQUIRE(read(MAD_HOST_REG_ROUTE_INPUT) == 4);
                REQUIRE(read(MAD_HOST_REG_ROUTE_SOURCE) == own_handle);
                REQUIRE(read(MAD_HOST_REG_SIZE_REQUEST) == 2);
                REQUIRE(read(MAD_HOST_REG_SIZE_IN_USE) == 2);
                REQUIRE(read(MAD_HOST_REG_DELAY_REQUEST) == 250);
                REQUIRE(read(MAD_HOST_REG_DELAY_IN_USE) == 261);
                REQUIRE(read(MAD_HOST_REG_ALIGN_GROUP) == 7);
                REQUIRE(read(MAD_HOST_REG_INPUT_STATUS) == 0);
            }

            THEN("one whose route is refused says so") {
                selection.route_input = 5;
                REQUIRE(read(MAD_HOST_REG_INPUT_STATUS) == MAD_INPUT_REFUSED);
            }

            THEN("one without a route reads 0") {
                selection.route_input = 6;
                REQUIRE(read(MAD_HOST_REG_ROUTE_SOURCE) == 0);
                REQUIRE(read(MAD_HOST_REG_DELAY_IN_USE) == 0);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
