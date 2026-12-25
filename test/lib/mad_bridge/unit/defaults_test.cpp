/**
 * @file
 * @test
 * The default setup: which routes it makes, and which cards it enables.
 */

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/defaults.h"
#include "mad_bridge/registers.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_defaults Default setup
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** A CAPACITY that does not get in the way. */
constexpr std::uint8_t enough = MAD_CAPACITY;

/** What stands for a card that sends and receives. */
constexpr std::uint16_t both = MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;

/** What stands for a mixer, which sends and receives as well. */
constexpr std::uint16_t mixer = MAD_CAP_MIXER | both;

/** No mixer that has just been added. */
constexpr mad_handle no_mixer{};

/**
 * Adds a card that is present and works, with two inputs.
 *
 * @param state The state.
 * @param caps Its capability flags.
 * @return Its entry. The first one's handle is 1, and so on.
 */
mad_state_card &add_card(mad_state &state, std::uint16_t caps) {
    mad_state_card &card = state.cards[state.card_count++];
    card.handle.value = state.card_count;
    card.card.contract = MAD_VERSION_CODE(2, 0, 0);
    card.card.caps = caps;
    card.card.input_count = 0x0202;
    card.abilities.inputs = 15;
    card.present = true;
    card.ready = true;
    return card;
}

/**
 * Makes a state in which the default setup is in charge.
 *
 * @param cards The capability flags of its cards.
 * @return The state, without routes.
 */
mad_state state_with(std::initializer_list<std::uint16_t> cards) {
    mad_state state{};
    state.on = true;
    state.defaults_apply = true;
    state.host_status = MAD_HOST_STARTUP_COMPLETE;
    for (const std::uint16_t caps : cards) {
        add_card(state, caps);
    }
    return state;
}

/**
 * Lists the routes in the order in which they were made.
 *
 * @param state The state.
 * @return For each route, its source, then its destination and input, such as
 * "1>2.1 ".
 */
std::string routes_of(const mad_state &state) {
    std::string text;
    for (std::size_t i = 0; i < state.route_count; ++i) {
        const mad_state_route &route = state.routes[i];
        text += std::to_string(route.source.value) + ">" +
                std::to_string(route.dest.value) + "." +
                std::to_string(route.input) + " ";
    }
    return text;
}

/**
 * Lists which cards are to be enabled.
 *
 * @param state The state.
 * @return A 1 or a 0 for each card.
 */
std::string enabled_in(const mad_state &state) {
    std::string text;
    for (std::size_t i = 0; i < state.card_count; ++i) {
        text +=
            std::to_string(mad_defaults_for(&state, &state.cards[i]).enable);
    }
    return text;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A system without a mixer}
 * @WHEN{The default setup is applied}
 * @THEN{Every sink plays the first sources, but not itself}
 * @END_SCENARIO
 */
TEST_CASE("Without a mixer, sources go straight to the sinks") {
    GIVEN("two sources, two sinks, and a card that is both") {
        mad_state state =
            state_with({MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK, both,
                        MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK});

        WHEN("the default setup is applied") {
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("every sink has as many as it has inputs") {
                REQUIRE(routes_of(state) == "1>2.1 1>3.1 1>5.1 3>2.2 4>3.2 "
                                            "3>5.2 ");
                REQUIRE(state.routes[0].refused);
                REQUIRE(enabled_in(state) == "11111");
                REQUIRE(
                    mad_defaults_for(&state, &state.cards[0]).input_enable ==
                    0);
                REQUIRE(
                    mad_defaults_for(&state, &state.cards[1]).input_enable ==
                    3);
            }

            THEN("applying it again changes nothing") {
                const std::string before = routes_of(state);
                mad_defaults_add_routes(&state, enough, no_mixer);
                REQUIRE(routes_of(state) == before);
            }
        }

        WHEN("a sink can use fewer inputs at once than it has") {
            state.cards[1].card.input_count = 0x0201;
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("it only gets as many as it can use") {
                REQUIRE(routes_of(state) == "1>2.1 1>3.1 1>5.1 4>3.2 3>5.2 ");
            }
        }

        WHEN("a bridge provides fewer inputs than its card has") {
            state.cards[1].abilities.inputs = 1;
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("only those are used") {
                REQUIRE(routes_of(state) == "1>2.1 1>3.1 1>5.1 4>3.2 3>5.2 ");
            }
        }
    }

    GIVEN("more routes than the smallest bridge has room for") {
        mad_state state{};
        state.on = true;
        for (int i = 0; i < 8; ++i) {
            add_card(state, MAD_CAP_AUDIO_SOURCE);
        }
        for (int i = 0; i < 9; ++i) {
            add_card(state, MAD_CAP_AUDIO_SINK).card.input_count = 0x0F0F;
        }

        WHEN("the default setup is applied") {
            mad_defaults_add_routes(&state, 1, no_mixer);

            THEN("it stops at the limit") {
                REQUIRE(mad_capacity_allows(1, 0, 0, state.route_count));
                REQUIRE_FALSE(
                    mad_capacity_allows(1, 0, 0, state.route_count + 1U));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system with two mixers and a processor}
 * @WHEN{The default setup is applied, and mixers come and go}
 * @THEN{Everything goes through one mixer, which only changes if it has to}
 * @END_SCENARIO
 */
TEST_CASE("With a mixer, everything goes through it") {
    GIVEN("a source, two mixers, a processor and a sink") {
        mad_state state =
            state_with({MAD_CAP_AUDIO_SOURCE, mixer, mixer,
                        MAD_CAP_PROCESSOR | both, MAD_CAP_AUDIO_SINK});
        mad_defaults_add_routes(&state, enough, no_mixer);
        REQUIRE(routes_of(state) == "1>2.1 2>5.1 ");
        REQUIRE(enabled_in(state) == "11001");

        WHEN("the mixer in use is removed") {
            state.cards[1].present = false;
            state.cards[1].ready = false;
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("no route changes, and the other one stays disabled") {
                REQUIRE(routes_of(state) == "1>2.1 2>5.1 ");
                REQUIRE(enabled_in(state) == "11001");
            }

            THEN("a mixer that is added now takes its place for good") {
                const mad_state_card &added = add_card(state, mixer);
                mad_defaults_add_routes(&state, enough, added.handle);
                REQUIRE(routes_of(state) == "6>5.1 1>6.1 ");
                REQUIRE(enabled_in(state) == "100011");
                state.cards[1].present = true;
                state.cards[1].ready = true;
                mad_defaults_add_routes(&state, enough, no_mixer);
                REQUIRE(routes_of(state) == "6>5.1 1>6.1 ");
                REQUIRE(enabled_in(state) == "100011");
            }
        }

        WHEN("another one takes over, and some inputs have align groups") {
            state.routes[0].align_group = 3;
            state.routes[1].align_group = 4;
            state.cards[1].present = false;
            const mad_state_card &added = add_card(state, mixer);
            mad_defaults_add_routes(&state, enough, added.handle);

            THEN("the inputs keep them, and the old mixer is not used") {
                REQUIRE(routes_of(state) == "0>2.1 6>5.1 1>6.1 ");
                REQUIRE(state.routes[0].align_group == 3);
                REQUIRE(state.routes[1].align_group == 4);
                mad_defaults_add_routes(&state, enough, no_mixer);
                REQUIRE(routes_of(state) == "0>2.1 6>5.1 1>6.1 ");
                REQUIRE(enabled_in(state) == "100011");
            }
        }

        WHEN("a mixer is added while the one in use works") {
            const mad_state_card &added = add_card(state, mixer);
            mad_defaults_add_routes(&state, enough, added.handle);

            THEN("it stays disabled") {
                REQUIRE(routes_of(state) == "1>2.1 2>5.1 ");
                REQUIRE(enabled_in(state) == "110010");
            }
        }

        WHEN("the mixer in use only lacks a stream") {
            state.cards[1].faults = 1U << unsigned{MAD_FAULT_NO_STREAM};
            const mad_state_card &added = add_card(state, mixer);
            mad_defaults_add_routes(&state, enough, added.handle);

            THEN("it stays in use, because it is not to blame") {
                REQUIRE(routes_of(state) == "1>2.1 2>5.1 ");
            }
        }
    }

    GIVEN("two mixers, of which the first does not work") {
        mad_state state = state_with(
            {MAD_CAP_AUDIO_SOURCE, mixer, mixer, MAD_CAP_AUDIO_SINK});
        state.cards[1].ready = false;

        WHEN("the default setup is applied") {
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("everything goes through the second") {
                REQUIRE(routes_of(state) == "1>3.1 3>4.1 ");
                REQUIRE(enabled_in(state) == "1011");
            }
        }
    }

    GIVEN("a system without a mixer, and an absent source") {
        mad_state state = state_with(
            {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK});
        mad_defaults_add_routes(&state, enough, no_mixer);
        REQUIRE(routes_of(state) == "1>3.1 2>3.2 ");
        state.cards[0].present = false;

        WHEN("a mixer is added") {
            const mad_state_card &added = add_card(state, mixer);
            mad_defaults_add_routes(&state, enough, added.handle);

            THEN("everything goes through it, the absent source included") {
                REQUIRE(routes_of(state) == "4>3.1 1>4.1 2>4.2 ");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A sink whose inputs are all in use}
 * @WHEN{Sources are removed and added}
 * @THEN{A new one only takes the input of one that has been removed}
 * @END_SCENARIO
 */
TEST_CASE("A new source does not disturb the others") {
    GIVEN("a sink whose two inputs are in use") {
        mad_state state = state_with(
            {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK});
        mad_defaults_add_routes(&state, enough, no_mixer);

        WHEN("a source is added while both of the others are there") {
            add_card(state, MAD_CAP_AUDIO_SOURCE);
            mad_defaults_add_routes(&state, enough, no_mixer);

            THEN("it is enabled, but has no route") {
                REQUIRE(routes_of(state) == "1>3.1 2>3.2 ");
                REQUIRE(enabled_in(state) == "1111");
            }
        }

        WHEN("a source is removed") {
            state.cards[1].present = false;
            mad_defaults_add_routes(&state, enough, no_mixer);
            REQUIRE(routes_of(state) == "1>3.1 2>3.2 ");

            THEN("a new one takes its input, and it does not get it back") {
                add_card(state, MAD_CAP_AUDIO_SOURCE);
                mad_defaults_add_routes(&state, enough, no_mixer);
                REQUIRE(routes_of(state) == "1>3.1 4>3.2 ");
                state.cards[1].present = true;
                mad_defaults_add_routes(&state, enough, no_mixer);
                REQUIRE(routes_of(state) == "1>3.1 4>3.2 ");
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Cards that this version can't work with}
 * @WHEN{The default setup is applied}
 * @THEN{They are left out}
 * @END_SCENARIO
 */
TEST_CASE("Cards of another version stay disabled") {
    GIVEN("a source with another contract, and one without an identity") {
        mad_state state =
            state_with({MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SOURCE,
                        MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK});
        state.cards[0].card.contract = MAD_VERSION_CODE(3, 0, 0);
        state.cards[1].card = {};
        mad_defaults_add_routes(&state, enough, no_mixer);

        THEN("neither is enabled, and neither has a route") {
            REQUIRE(routes_of(state) == "3>4.1 ");
            REQUIRE(enabled_in(state) == "0011");
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A state in which the default setup is in charge}
 * @WHEN{Startup is not complete, the system is off, or a user has decided}
 * @THEN{It no longer is}
 * @END_SCENARIO
 */
TEST_CASE("The default setup has to be in charge") {
    GIVEN("a state in which it is") {
        mad_state state = state_with({});
        REQUIRE(mad_defaults_are_used(&state));

        THEN("it no longer is before startup is complete") {
            state.host_status = 0;
            REQUIRE_FALSE(mad_defaults_are_used(&state));
        }
        THEN("it no longer is while the system is off") {
            state.on = false;
            REQUIRE_FALSE(mad_defaults_are_used(&state));
        }
        THEN("it no longer is once a user has decided") {
            state.defaults_apply = false;
            REQUIRE_FALSE(mad_defaults_are_used(&state));
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
