/**
 * @file
 * @test
 * The frame size of every stream, and the delay of every route.
 */

#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "mad_bridge/registers.h"
#include "mad_bridge/routes.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_routes Routes
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/**
 * A state at 48 kHz with four cards, whose handles are 1 to 4. All of their
 * bridges are like the example in the specification.
 *
 * @return The state.
 */
mad_state four_cards() {
    mad_state state{};
    state.rate = 480;
    state.card_count = 4;
    for (std::uint16_t i = 0; i < state.card_count; ++i) {
        mad_state_card &card = state.cards[i];
        card.handle.value = static_cast<std::uint16_t>(i + 1);
        card.abilities.safe_size = 6;
        card.abilities.min_size = 1;
        card.abilities.receive_frames = 1;
        card.abilities.send_time_us = 50;
        card.abilities.receive_time_us = 50;
        card.abilities.max_delay_us = 2000;
    }
    return state;
}

/**
 * Adds a route that has not been accepted yet.
 *
 * @param state The state.
 * @param source The handle of the card that sends.
 * @param dest The handle of the card that receives.
 * @return The route.
 */
mad_state_route &add_route(mad_state &state, std::uint16_t source,
                           std::uint16_t dest) {
    mad_state_route &route = state.routes[state.route_count++];
    route = {};
    route.source.value = source;
    route.dest.value = dest;
    route.input = 1;
    route.refused = true;
    return route;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A route between two bridges that are like the specified example}
 * @WHEN{It is planned at different rates, or with a requested size or delay}
 * @THEN{Its delay is what the specified formula gives}
 * @END_SCENARIO
 */
TEST_CASE("A route's delay follows from its bridges and the rate") {
    GIVEN("a route between two bridges") {
        mad_state state = four_cards();
        const mad_state_route &route = add_route(state, 1, 2);

        WHEN("it is planned at 48 kHz") {
            mad_routes_plan(&state);

            THEN("its delay is 19 samples, as in the specification") {
                REQUIRE_FALSE(route.refused);
                REQUIRE(state.cards[0].size_in_use == 6);
                REQUIRE(state.cards[1].size_in_use == 0);
                REQUIRE(route.delay == 19);
            }
        }

        WHEN("it is planned at 384 kHz") {
            state.rate = 3840;
            mad_routes_plan(&state);

            THEN("frames hold more samples, and the network needs longer") {
                // 2 x 48 samples, and 167 us.
                REQUIRE(route.delay == 96 + 65);
            }
        }

        WHEN("the network time is set") {
            state.network_time_us = 127;
            mad_routes_plan(&state);

            THEN("it is used instead of the default") {
                // 227 us, which is 10.9 samples.
                REQUIRE(route.delay == 12 + 11);
            }
        }

        WHEN("a smaller frame size is requested") {
            state.cards[0].size_request = 2;
            mad_routes_plan(&state);

            THEN("it is used, even if it is not known to be safe") {
                REQUIRE(state.cards[0].size_in_use == 2);
                REQUIRE(route.delay == 4 + 7);
            }
        }

        WHEN("a delay is requested") {
            state.routes[0].delay_request_us = 1000;
            mad_routes_plan(&state);

            THEN("it is rounded to the nearest sample") {
                REQUIRE(route.delay == 48);
                state.rate = 441;
                mad_routes_plan(&state);
                REQUIRE(route.delay == 44);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A stream with a listener}
 * @WHEN{Another listener needs larger frames, or a common delay}
 * @THEN{Both use them, unless the first one could not go on}
 * @END_SCENARIO
 */
TEST_CASE("Routes that depend on each other are planned together") {
    GIVEN("a stream with a listener that needs small frames") {
        mad_state state = four_cards();
        state.cards[0].abilities.safe_size = 1;
        state.cards[1].abilities.safe_size = 2;
        const mad_state_route &first = add_route(state, 1, 2);
        mad_routes_plan(&state);
        REQUIRE(state.cards[0].size_in_use == 2);
        REQUIRE(first.delay == 4 + 7);

        WHEN("a listener that needs larger frames is added") {
            const mad_state_route &second = add_route(state, 1, 3);

            THEN("the stream uses the larger ones for both") {
                mad_routes_plan(&state);
                REQUIRE_FALSE(second.refused);
                REQUIRE(state.cards[0].size_in_use == 6);
                REQUIRE(first.delay == 19);
                REQUIRE(second.delay == 19);
            }

            THEN("it is refused if the first one could not go on") {
                state.cards[1].abilities.max_delay_us = 300;
                mad_routes_plan(&state);
                REQUIRE(second.refused);
                REQUIRE(second.delay == 0);
                REQUIRE_FALSE(first.refused);
                REQUIRE(first.delay == 4 + 7);
                REQUIRE(state.cards[0].size_in_use == 2);
            }
        }

        WHEN("it shares an align group with a slower route") {
            state.cards[3].abilities.receive_time_us = 500;
            mad_state_route &slow = add_route(state, 3, 4);
            slow.align_group = 7;
            state.routes[0].align_group = 7;
            mad_state_route &apart = add_route(state, 3, 2);
            apart.align_group = 8;

            THEN("both have the longer delay, and others are not affected") {
                mad_routes_plan(&state);
                // 577 us, which is 27.7 samples.
                REQUIRE(slow.delay == 12 + 28);
                REQUIRE(first.delay == slow.delay);
                REQUIRE(apart.delay == 19);
            }

            THEN("the slower one is refused if the first can't wait so long") {
                state.cards[1].abilities.max_delay_us = 500;
                mad_routes_plan(&state);
                REQUIRE(slow.refused);
                REQUIRE(first.delay == 4 + 7);
                REQUIRE(apart.delay == 19);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A route that has been accepted}
 * @WHEN{It becomes impossible}
 * @THEN{It is refused, and accepted again as soon as it is possible}
 * @END_SCENARIO
 */
TEST_CASE("Routes that are not possible are refused") {
    GIVEN("two routes that have been accepted") {
        mad_state state = four_cards();
        const mad_state_route &changing = add_route(state, 1, 2);
        const mad_state_route &other = add_route(state, 3, 4);
        mad_routes_plan(&state);
        REQUIRE(changing.delay == 19);

        WHEN("the frame size requested is too small for one side") {
            state.cards[0].size_request = 2;
            const std::size_t side = GENERATE_COPY(0U, 1U);
            state.cards[side].abilities.min_size = 3;
            mad_routes_plan(&state);

            THEN("that route is refused, and no other") {
                REQUIRE(changing.refused);
                REQUIRE(changing.delay == 0);
                REQUIRE(state.cards[0].size_in_use == 0);
                REQUIRE_FALSE(other.refused);
                REQUIRE(other.delay == 19);
            }

            THEN("it is accepted once the request is gone") {
                state.cards[0].size_request = 0;
                mad_routes_plan(&state);
                REQUIRE_FALSE(changing.refused);
                REQUIRE(changing.delay == 19);
            }
        }

        WHEN("the delay requested is just within the limit, or beyond it") {
            state.routes[0].delay_request_us = 2000;
            mad_routes_plan(&state);
            const bool at_limit = changing.refused;
            state.routes[0].delay_request_us = 2030;
            mad_routes_plan(&state);

            THEN("only the second is refused") {
                REQUIRE_FALSE(at_limit);
                REQUIRE(changing.refused);
            }
        }

        WHEN("one of its cards is no longer listed") {
            state.routes[0].source.value = 99;
            mad_routes_plan(&state);

            THEN("it is refused") { REQUIRE(changing.refused); }
        }

        WHEN("the bridge at either end speaks another version") {
            for (const std::size_t end : {0U, 1U}) {
                CAPTURE(end);
                mad_state foreign = four_cards();
                add_route(foreign, 1, 2);
                foreign.cards[end].faults = 1U << unsigned{MAD_FAULT_VERSION};
                mad_routes_plan(&foreign);
                REQUIRE(foreign.routes[0].refused);
            }

            THEN("the route is refused") { SUCCEED("checked above"); }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Inputs that belong to align groups}
 * @WHEN{They lose their source, or a card is swapped}
 * @THEN{Each input keeps its align group, unless its own card is gone}
 * @END_SCENARIO
 */
TEST_CASE("An input keeps its align group without a source") {
    GIVEN("two inputs in an align group, and one in none") {
        mad_state state = four_cards();
        add_route(state, 1, 2).align_group = 7;
        add_route(state, 3, 4).align_group = 7;
        add_route(state, 1, 3);
        state.routes[0].delay_request_us = 1000;
        mad_routes_plan(&state);
        REQUIRE(state.routes[1].delay == 48);

        WHEN("the card that sends to the first is swapped") {
            mad_routes_drop_card(&state, {1});
            mad_routes_plan(&state);

            THEN("only the align group is left, and holds nobody up") {
                REQUIRE(state.route_count == 2);
                REQUIRE(state.routes[0].source.value == 0);
                REQUIRE(state.routes[0].align_group == 7);
                REQUIRE(state.routes[0].delay_request_us == 0);
                REQUIRE(state.routes[0].delay == 0);
                REQUIRE_FALSE(state.routes[0].refused);
                REQUIRE(state.routes[1].delay == 19);
            }
        }

        WHEN("the card with the first input is swapped") {
            mad_routes_drop_card(&state, {2});

            THEN("nothing is left of it") {
                REQUIRE(state.route_count == 2);
                REQUIRE(state.routes[0].dest.value == 4);
                REQUIRE(state.routes[1].dest.value == 3);
            }
        }

        WHEN("every source is taken away") {
            mad_routes_clear(&state);

            THEN("the align groups are left") {
                REQUIRE(state.route_count == 2);
                REQUIRE(state.routes[0].align_group == 7);
                REQUIRE(state.routes[1].align_group == 7);
                REQUIRE(mad_routes_are_possible(&state));
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
