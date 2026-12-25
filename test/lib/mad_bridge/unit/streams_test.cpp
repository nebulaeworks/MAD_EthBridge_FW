/**
 * @file
 * @test
 * What a bridge tells its audio to send and receive.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

#include "bench.h"
#include "panel.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_streams Streams
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/**
 * Adds a route to a state.
 *
 * @param state The state.
 * @param source The handle of the card that sends.
 * @param dest The handle of the card that receives.
 * @param input The input that it receives on.
 */
void add_route(mad_state &state, std::uint16_t source, std::uint16_t dest,
               std::uint8_t input) {
    state.routes[state.route_count++] = {.dest = {dest},
                                         .input = input,
                                         .align_group = 0,
                                         .source = {source},
                                         .delay_request_us = 0,
                                         .delay = 19,
                                         .refused = false};
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a card that can send}
 * @WHEN{The card is enabled or disabled, and routes come and go}
 * @THEN{Its stream is sent only while it is enabled and somebody receives it}
 * @END_SCENARIO
 */
TEST_CASE("A bridge sends its card's stream only if it is wanted") {
    GIVEN("a bridge whose card is enabled, and a route from it") {
        Panel panel;
        panel.bench.bridge->card.own.values.enable = 1;
        panel.state->cards[0].size_in_use = 4;
        add_route(*panel.state, own_handle, peer_handle, 1);
        panel.publish();
        panel.run_for(200 * ms);
        const auto last_plan = [&] { return panel.bench.plans.back(); };

        WHEN("nothing else happens") {
            THEN("it sends the stream, and says so once") {
                REQUIRE(last_plan().rate == 480);
                REQUIRE_FALSE(last_plan().is_changing);
                REQUIRE(last_plan().sends_as.value == own_handle);
                REQUIRE(last_plan().frame_samples == 4);
                const auto count = panel.bench.plans.size();
                panel.run_for(3 * second);
                REQUIRE(panel.bench.plans.size() == count);
            }
        }

        WHEN("the rate is higher") {
            panel.state->rate = 1920;
            panel.state->host_status |= MAD_HOST_RATE_CHANGING;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("each frame holds as many base samples as before") {
                REQUIRE(last_plan().rate == 1920);
                REQUIRE(last_plan().is_changing);
                REQUIRE(last_plan().frame_samples == 16);
            }
        }

        WHEN("a new frame size applies in 200 ms") {
            panel.state->cards[0].size_in_use = 2;
            panel.state->apply_at.ns = panel.bench.now + 200 * ms;
            panel.publish();
            panel.run_for(199 * ms);
            const auto early = last_plan().frame_samples;
            panel.run_for(1 * ms);

            THEN("it is used from then on, and not before") {
                REQUIRE(early == 4);
                REQUIRE(last_plan().frame_samples == 2);
            }
        }

        WHEN("the card is disabled") {
            panel.bench.bridge->card.own.values.enable = 0;
            panel.run_for(1 * ms);

            THEN("it sends nothing") {
                REQUIRE(last_plan().sends_as.value == 0);
            }
        }

        WHEN("the card that receives is unplugged") {
            panel.state->cards[1].present = false;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("it sends nothing") {
                REQUIRE(last_plan().sends_as.value == 0);
            }
        }

        WHEN("the route is refused") {
            panel.state->routes[0].refused = true;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("it sends nothing") {
                REQUIRE(last_plan().sends_as.value == 0);
            }
        }

        WHEN("the system is switched off") {
            panel.state->on = false;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("it sends nothing") {
                REQUIRE(last_plan().sends_as.value == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card has inputs with routes}
 * @WHEN{The sources are enabled, disabled or refused}
 * @THEN{Its audio knows where each input gets its samples, with what delay,
 * and whether any should come}
 * @END_SCENARIO
 */
TEST_CASE("A bridge knows what its card's inputs receive") {
    GIVEN("a bridge whose card has a route to its input 3") {
        Panel panel;
        add_route(*panel.state, peer_handle, own_handle, 3);
        add_route(*panel.state, own_handle, peer_handle, 1);
        panel.publish();
        panel.bench.hear_audio_card(peer_id, old_id);
        panel.run_for(200 * ms);
        const auto input = [&](std::size_t number) {
            return panel.bench.plans.back().inputs[number - 1];
        };

        WHEN("the source is enabled") {
            THEN("its audio expects the stream, on that input only") {
                REQUIRE(input(3).source.value == peer_handle);
                REQUIRE(mad_bridge_id_compare(input(3).bridge, peer_id) == 0);
                REQUIRE(input(3).delay == 19);
                REQUIRE_FALSE(input(3).refused);
                REQUIRE(input(3).is_expected);
                REQUIRE(input(1).source.value == 0);
                REQUIRE(input(15).source.value == 0);
            }
        }

        WHEN("the source is disabled") {
            panel.bench.hear_audio_card(peer_id, old_id, false);
            panel.run_for(1 * ms);

            THEN("the route stays, but nothing is expected") {
                REQUIRE(input(3).source.value == peer_handle);
                REQUIRE_FALSE(input(3).is_expected);
            }
        }

        WHEN("the route is refused") {
            panel.state->routes[0].refused = true;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("its audio knows that") { REQUIRE(input(3).refused); }
        }

        WHEN("the state lists another card in place of its own") {
            panel.state->cards[0].card.id = 0x0098;
            panel.publish();
            panel.run_for(200 * ms);

            THEN("nothing is received for that one") {
                REQUIRE(input(3).source.value == 0);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
