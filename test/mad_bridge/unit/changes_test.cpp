/**
 * @file
 * @test
 * What controllers can change in the shared state by writing to Host
 * registers.
 */

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_changes Changes
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The ID of every card. */
constexpr std::uint16_t card_id = 0x0042;

/** The handles of the three cards. */
constexpr std::uint16_t first_card = 0x0701;
constexpr std::uint16_t second_card = 0x0702;
constexpr std::uint16_t third_card = 0x0703;

/** What every bridge can do. */
constexpr mad_bridge_abilities abilities{.rates = MAD_RATE_48000,
                                         .inputs = 2,
                                         .safe_size = 6,
                                         .min_size = 2,
                                         .receive_frames = 1,
                                         .send_time_us = 50,
                                         .receive_time_us = 50,
                                         .max_delay_us = 2000,
                                         .hot_plug = true,
                                         .aux_power = false,
                                         .capacity = MAD_CAPACITY};

/** The bridges of the three cards. */
constexpr std::array<mad_bridge_id, 3> peers{
    {peer_id, {{0x02, 0, 0, 0, 0, 3}}, {{0x02, 0, 0, 0, 0, 4}}}};

/**
 * Delivers a BRIDGE message from a bridge with a card.
 *
 * @param bench The bridge under test.
 * @param from Who sends it.
 * @param follows Which coordinator it follows.
 */
void hear(Bench &bench, mad_bridge_id from, mad_bridge_id follows) {
    mad_bridge_message message{};
    message.sender = {from, true, false, false, false};
    message.follows = follows;
    message.card.id = card_id;
    message.card.contract = MAD_VERSION_CODE(2, 0, 0);
    message.status = MAD_STATUS_READY;
    message.abilities = abilities;
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    bench.deliver(frame);
}

/**
 * Lets time pass until the bridge, as coordinator, has nothing left to change
 * in the shared state.
 *
 * @param bench The bridge under test.
 */
void settle(Bench &bench) {
    for (const mad_bridge_id bridge : peers) {
        hear(bench, bridge, own_id);
    }
    bench.run_for(100 * ms);
    const mad_store &store = bench.bridge->store;
    for (int i = 0; store.next_waiting || store.has_draft; ++i) {
        REQUIRE(i < 10);
        bench.run_for(100 * ms);
    }
}

/**
 * A state with three cards and no routes, for which the default setup is in
 * charge.
 *
 * @param host_status Its HOST_STATUS.
 * @return The state.
 */
std::unique_ptr<mad_state> make_first_state(std::uint16_t host_status) {
    auto state = make_state({5, 1, old_id}, 0);
    state->host_status = host_status;
    state->defaults_apply = true;
    for (const mad_bridge_id bridge : peers) {
        add_card(*state, bridge, card_id);
        state->cards[state->card_count - 1].abilities = abilities;
    }
    return state;
}

/**
 * Has the bridge follow a coordinator that disappears, and take its place.
 *
 * @param bench The bridge under test.
 * @param state The state of that coordinator.
 */
void become_coordinator(Bench &bench, const mad_state &state) {
    bench.hear_coordinator(state);
    bench.run_for(755 * ms);
    for (int i = 0; !mad_bridge_is_coordinator(bench.bridge.get()); ++i) {
        REQUIRE(i < 2000);
        hear(bench, peer_id, old_id);
        bench.run_for(1 * ms);
    }
}

/**
 * Has the bridge take over a state with three cards and no routes, for which
 * the default setup is in charge.
 *
 * @param bench The bridge under test.
 * @param host_status The HOST_STATUS in that state.
 * @param prepare Makes any other changes to that state.
 */
void take_over(Bench &bench,
               std::uint16_t host_status = MAD_HOST_STARTUP_COMPLETE,
               const std::function<void(mad_state &)> &prepare = {}) {
    const auto state = make_first_state(host_status);
    if (prepare) {
        prepare(*state);
    }
    become_coordinator(bench, *state);
    settle(bench);
    REQUIRE(bench.held().card_count == state->card_count);
    REQUIRE(bench.held().defaults_apply == state->defaults_apply);
    bench.sent.clear();
}

/**
 * Makes a command that writes Host registers.
 *
 * @param address The first register.
 * @param values What to write.
 * @return The command, which selects input 1 of the second card, and the first
 * card as its source.
 */
mad_command make_write(mad_host_register address,
                       std::initializer_list<std::uint16_t> values) {
    mad_command command{};
    command.target.value = MAD_HOST_HANDLE;
    command.address = address;
    command.opcode = MAD_OPCODE_WRITE;
    for (const std::uint16_t value : values) {
        command.values[command.count++] = value;
    }
    command.route_dest = second_card;
    command.route_input = 1;
    command.route_source = first_card;
    return command;
}

/**
 * Sends a command, and waits until the coordinator has published any change.
 *
 * @param bench The bridge under test.
 * @param command The command.
 * @return The result.
 */
int carry_out(Bench &bench, const mad_command &command) {
    static std::uint16_t id = 0;
    send(bench, command, peer_id, ++id);
    const int result = last_result(bench);
    settle(bench);
    return result;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator with three cards}
 * @WHEN{A controller changes routes}
 * @THEN{The shared state has them, if they are possible}
 * @END_SCENARIO
 */
TEST_CASE("A controller can change the routes") {
    const mad_command apply = make_write(MAD_HOST_REG_ROUTE_APPLY, {1});

    GIVEN("a coordinator for which the default setup is in charge") {
        Bench bench;
        take_over(bench);
        const mad_state &state = bench.bridge->store.current;

        WHEN("a route is applied") {
            REQUIRE(carry_out(bench, apply) == MAD_RESULT_SUCCESS);

            THEN("it is in place, and the default setup ends") {
                REQUIRE(state.route_count == 1);
                REQUIRE(state.routes[0].source.value == first_card);
                REQUIRE(state.routes[0].dest.value == second_card);
                REQUIRE(state.routes[0].input == 1);
                REQUIRE(state.routes[0].delay == 19);
                REQUIRE_FALSE(state.defaults_apply);
                REQUIRE(state.is_chosen);
            }

            THEN("applying it again changes nothing") {
                const std::uint32_t change = state.version.change;
                REQUIRE(carry_out(bench, apply) == MAD_RESULT_SUCCESS);
                REQUIRE(state.version.change == change);
            }

            THEN("it can be taken away") {
                mad_command remove = apply;
                remove.route_source = 0;
                REQUIRE(carry_out(bench, remove) == MAD_RESULT_SUCCESS);
                REQUIRE(state.route_count == 0);
            }

            THEN("another source starts with a safe delay") {
                REQUIRE(carry_out(bench, make_write(MAD_HOST_REG_DELAY_REQUEST,
                                                    {1000})) ==
                        MAD_RESULT_SUCCESS);
                REQUIRE(state.routes[0].delay == 48);
                mad_command other = apply;
                other.route_source = third_card;
                REQUIRE(carry_out(bench, other) == MAD_RESULT_SUCCESS);
                REQUIRE(state.route_count == 1);
                REQUIRE(state.routes[0].source.value == third_card);
                REQUIRE(state.routes[0].delay == 19);
            }
        }

        WHEN("several changes are made at once") {
            const std::uint32_t change = state.version.change;
            for (std::uint16_t input = 1; input <= 2; ++input) {
                mad_command command = apply;
                command.route_input = input;
                send(bench, command, old_id, input);
                command.route_dest = third_card;
                send(bench, command, old_id,
                     static_cast<std::uint16_t>(input + 2));
            }
            settle(bench);

            THEN("they end up in the state in as few versions as possible") {
                REQUIRE(state.route_count == 4);
                REQUIRE(state.version.change <= change + 2);
            }
        }

        WHEN("a route is not possible") {
            mad_command command = apply;

            THEN("it is refused if the card has no such input") {
                command.route_input = 3;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
                command.route_input = 0;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
            }

            THEN("it is refused if either card does not exist") {
                command.route_source = 99;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
                command.route_source = first_card;
                command.route_dest = 99;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
            }

            REQUIRE(state.route_count == 0);
            REQUIRE(state.defaults_apply);
        }
    }

    GIVEN("a coordinator that has not completed startup") {
        Bench bench;
        take_over(bench, 0);

        WHEN("a route is applied") {
            const int result = carry_out(bench, apply);

            THEN("it is refused, because it would end the default setup") {
                REQUIRE(result == MAD_RESULT_REFUSED);
                REQUIRE(bench.held().defaults_apply);
            }
        }
    }

    GIVEN("a bridge that is not the coordinator") {
        Bench bench;
        bench.hear_coordinator(*make_state({5, 1, old_id}, 111));

        WHEN("a route is applied") {
            send(bench, apply, peer_id, 1);

            THEN("there is no answer from the coordinator") {
                REQUIRE(last_result(bench) == MAD_RESULT_NO_ANSWER);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A route}
 * @WHEN{A controller asks for a frame size, a delay, or an align group}
 * @THEN{It is used, or refused with nothing changed}
 * @END_SCENARIO
 */
TEST_CASE("A controller can tune a route") {
    GIVEN("a coordinator with a route from the first card to the second") {
        Bench bench;
        take_over(bench);
        const mad_state &state = bench.bridge->store.current;
        REQUIRE(carry_out(bench, make_write(MAD_HOST_REG_ROUTE_APPLY, {1})) ==
                MAD_RESULT_SUCCESS);
        const mad_state_route &route = state.routes[0];
        const std::uint32_t change = state.version.change;

        WHEN("a size, a delay and an align group are written together") {
            // SIZE_IN_USE and DELAY_IN_USE are in between.
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_SIZE_REQUEST,
                                            {2, 9, 500, 9, 7}));

            THEN("they all apply, and what only reads is passed over") {
                REQUIRE(result == MAD_RESULT_SUCCESS);
                REQUIRE(state.cards[0].size_in_use == 2);
                REQUIRE(route.delay_request_us == 500);
                REQUIRE(route.align_group == 7);
                REQUIRE(route.delay == 24);
                REQUIRE(state.version.change == change + 1);
            }
        }

        WHEN("one of several values can't be used") {
            for (const mad_command &command :
                 {make_write(MAD_HOST_REG_SIZE_REQUEST, {1, 0, 500}),
                  make_write(MAD_HOST_REG_SIZE_REQUEST, {7, 0, 500}),
                  make_write(MAD_HOST_REG_SIZE_REQUEST, {2, 0, 2100}),
                  make_write(MAD_HOST_REG_SIZE_REQUEST, {258, 0, 500}),
                  make_write(MAD_HOST_REG_NETWORK_TIME, {5000}),
                  make_write(MAD_HOST_REG_SIZE_REQUEST, {2, 0, 0, 0, 256}),
                  make_write(MAD_HOST_REG_DELAY_REQUEST,
                             {0, 0, 7, 0, 0, 0, 0, 0, 5000})}) {
                CAPTURE(command.address, command.values[0], command.values[2]);
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
            }

            THEN("nothing changes") {
                REQUIRE(state.version.change == change);
                REQUIRE(state.cards[0].size_request == 0);
                REQUIRE(state.network_time_us == 0);
                REQUIRE(route.delay == 19);
            }
        }

        WHEN("only a size is written") {
            REQUIRE(carry_out(bench, make_write(MAD_HOST_REG_SIZE_REQUEST,
                                                {3})) == MAD_RESULT_SUCCESS);

            THEN("it applies") { REQUIRE(state.cards[0].size_in_use == 3); }
        }

        WHEN("commands that can't be used follow others that can") {
            // The first is published at once, so the others share a draft.
            send(bench, make_write(MAD_HOST_REG_NETWORK_TIME, {50}), old_id,
                 11);
            send(bench, make_write(MAD_HOST_REG_ALIGN_GROUP, {7}), old_id, 12);
            REQUIRE(bench.bridge->store.has_draft);
            send(bench, make_write(MAD_HOST_REG_SIZE_REQUEST, {2, 0, 2100}),
                 old_id, 13);
            REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            mad_command other =
                make_write(MAD_HOST_REG_ROUTE_APPLY, {1, 0, 0, 0, 2100});
            other.route_input = 2;
            send(bench, other, old_id, 14);
            REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            send(bench, make_write(MAD_HOST_REG_NETWORK_TIME, {5000}), old_id,
                 15);
            REQUIRE(last_result(bench) == MAD_RESULT_REFUSED);
            settle(bench);

            THEN("only the others apply") {
                REQUIRE(state.network_time_us == 50);
                REQUIRE(state.route_count == 1);
                REQUIRE(route.align_group == 7);
                REQUIRE(route.delay_request_us == 0);
                REQUIRE(state.cards[0].size_request == 0);
            }
        }

        WHEN("an input that no card can have is given an align group") {
            mad_command command = make_write(MAD_HOST_REG_ALIGN_GROUP, {7});
            command.route_input = 16;

            THEN("it is refused") {
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
            }
        }

        WHEN("an input without a source is given an align group") {
            mad_command command = make_write(MAD_HOST_REG_ALIGN_GROUP, {7});
            command.route_input = 2;
            REQUIRE(carry_out(bench, command) == MAD_RESULT_SUCCESS);

            THEN("it is kept until it is taken away again") {
                REQUIRE(state.route_count == 2);
                REQUIRE(state.routes[1].align_group == 7);
                command.values[0] = 0;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_SUCCESS);
                REQUIRE(state.route_count == 1);
            }

            THEN("it can't have a size or a delay") {
                command.values[0] = 3;
                command.address = MAD_HOST_REG_SIZE_REQUEST;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
                command.address = MAD_HOST_REG_DELAY_REQUEST;
                REQUIRE(carry_out(bench, command) == MAD_RESULT_REFUSED);
            }
        }

        WHEN("the network time is raised") {
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_NETWORK_TIME, {127}));

            THEN("every delay allows for it") {
                REQUIRE(result == MAD_RESULT_SUCCESS);
                REQUIRE(route.delay == 23);
            }
        }
    }

    GIVEN("a coordinator for which the default setup is in charge") {
        Bench bench;
        take_over(bench);

        WHEN("a rate that is not possible is asked for") {
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_RATE_REQUEST, {960}));

            THEN("the request is kept, and the default setup goes on") {
                REQUIRE(result == MAD_RESULT_SUCCESS);
                REQUIRE(bench.held().rate_request == 960);
                REQUIRE(bench.held().rate == 480);
                REQUIRE((bench.held().host_status & MAD_HOST_RATE_NOT_USED) !=
                        0);
                REQUIRE(bench.held().defaults_apply);
            }
        }

        WHEN("an input is given an align group") {
            REQUIRE(carry_out(bench, make_write(MAD_HOST_REG_ALIGN_GROUP,
                                                {7})) == MAD_RESULT_SUCCESS);

            THEN("the default setup goes on") {
                REQUIRE(bench.held().route_count == 1);
                REQUIRE(bench.held().defaults_apply);
            }
        }
    }

    GIVEN("a bridge that has only just become the coordinator") {
        Bench bench;
        const auto state = make_first_state(MAD_HOST_STARTUP_COMPLETE);
        bench.hear_coordinator(*state);
        bench.hear_bridge(peers[2], old_id, {5, 2, old_id});
        become_coordinator(bench, *state);
        REQUIRE(bench.bridge->coordination.sync.request.active);

        WHEN("a route is applied") {
            send(bench, make_write(MAD_HOST_REG_ROUTE_APPLY, {1}), peer_id, 21);

            THEN("nothing can be changed until it has looked for a newer "
                 "state") {
                REQUIRE(last_result(bench) == MAD_RESULT_NO_ANSWER);
            }
        }
    }

    GIVEN("a coordinator that has not completed startup") {
        Bench bench;
        take_over(bench, 0);

        WHEN("an input is given an align group") {
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_ALIGN_GROUP, {7}));

            THEN("that is allowed, because the default setup goes on") {
                REQUIRE(result == MAD_RESULT_SUCCESS);
            }
        }
    }

    GIVEN("a route that has been refused because of its delay") {
        Bench bench;
        take_over(bench, MAD_HOST_STARTUP_COMPLETE, [](mad_state &state) {
            state.defaults_apply = false;
            state.is_chosen = true;
            state.route_count = 1;
            state.routes[0].source.value = first_card;
            state.routes[0].dest.value = second_card;
            state.routes[0].input = 1;
            state.routes[0].delay_request_us = 3000;
        });
        const mad_state_route &route = bench.held().routes[0];
        REQUIRE(route.refused);

        WHEN("it is applied again as it is") {
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_ROUTE_APPLY, {1}));

            THEN("it is refused again") {
                REQUIRE(result == MAD_RESULT_REFUSED);
            }
        }

        WHEN("its source is given a size that is too small") {
            const int result =
                carry_out(bench, make_write(MAD_HOST_REG_SIZE_REQUEST, {1}));

            THEN("that is refused") { REQUIRE(result == MAD_RESULT_REFUSED); }
        }

        WHEN("it is applied with another delay") {
            const int result = carry_out(
                bench, make_write(MAD_HOST_REG_ROUTE_APPLY, {1, 0, 0, 0, 500}));

            THEN("it works") {
                REQUIRE(result == MAD_RESULT_SUCCESS);
                REQUIRE_FALSE(bench.held().routes[0].refused);
                REQUIRE(bench.held().routes[0].delay == 24);
            }
        }
    }

    GIVEN("a small system with all but one of the routes it has room for") {
        constexpr std::uint16_t room = 64;
        Bench bench(1);
        take_over(bench, MAD_HOST_STARTUP_COMPLETE, [](mad_state &state) {
            for (const std::uint8_t last : {5, 6}) {
                add_card(state, {{0x02, 0, 0, 0, 0, last}}, card_id);
            }
            for (std::uint16_t i = 0; i < room - 1; ++i) {
                mad_state_route &route = state.routes[state.route_count++];
                route.dest.value =
                    static_cast<std::uint16_t>(first_card + i / 15);
                route.input = static_cast<std::uint8_t>(1 + i % 15);
                route.align_group = 1;
            }
        });
        mad_command command = make_write(MAD_HOST_REG_ALIGN_GROUP, {2});
        command.route_dest = 0x0705;

        WHEN("a card whose bridge has not been heard yet is disabled") {
            mad_command disable{};
            disable.controller.value = first_card;
            disable.target.value = 0x0705;
            disable.address = MAD_REG_CONTROL;
            disable.opcode = MAD_OPCODE_WRITE;
            disable.count = 1;
            REQUIRE(bench.held().cards[4].present);
            REQUIRE(carry_out(bench, disable) == MAD_RESULT_SUCCESS);

            THEN("that may be a change, so the default setup ends") {
                REQUIRE_FALSE(bench.held().defaults_apply);
            }
        }

        WHEN("two more are added") {
            command.route_input = 14;
            const int first = carry_out(bench, command);
            command.route_input = 15;
            const int second = carry_out(bench, command);

            THEN("only the first fits") {
                REQUIRE(first == MAD_RESULT_SUCCESS);
                REQUIRE(second == MAD_RESULT_REFUSED);
                REQUIRE(bench.held().route_count == room);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
