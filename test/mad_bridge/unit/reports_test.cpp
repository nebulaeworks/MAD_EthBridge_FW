/**
 * @file
 * @test
 * REPORT messages, what controllers read about them, and the fault for an input
 * that does not receive its stream.
 */

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"
#include "panel.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_reports Reports
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** A third bridge. */
constexpr mad_bridge_id third_id{{0x02, 0, 0, 0, 0, 3}};

/** The handle of its card. */
constexpr std::uint16_t third_handle = 0x0703;

/** What the shared state shows for an input without its stream. */
constexpr std::uint16_t no_stream = 1U << unsigned{MAD_FAULT_NO_STREAM};

/**
 * Finds the REPORT messages that a bridge has sent.
 *
 * @param bench The bridge.
 * @return The messages, in order.
 */
std::vector<mad_card_report> reports_from(const Bench &bench) {
    constexpr std::size_t start =
        MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
    std::vector<mad_card_report> found;
    for (const Frame &frame : bench.sent) {
        if (frame[16] == MAD_MESSAGE_REPORT) {
            REQUIRE(frame[15] == MAD_FRAME_REQUEST);
            mad_card_report report{};
            REQUIRE(mad_read_report(frame.data() + start, frame.size() - start,
                                    &report));
            found.push_back(report);
        }
    }
    return found;
}

/**
 * A coordinator that has two other bridges, with a route from the card of the
 * first to that of the second.
 */
struct Pair {
    /** The coordinator, which is under test. */
    Bench bench;

    /** Whether the bridge of the card that sends is there. */
    bool has_source{true};

    /** Whether the card that sends is enabled. */
    bool is_source_enabled{true};

    /** Whether the card that receives is enabled. */
    bool is_dest_enabled{true};

    /** Lets it take over a state with the route in it. */
    Pair() {
        const auto state = make_state({5, 1, old_id}, 111);
        state->is_chosen = true;
        add_card(*state, peer_id, 0x0042);
        add_card(*state, third_id, 0x0042);
        state->route_count = 1;
        state->routes[0] = {.dest = {0x0702},
                            .input = 1,
                            .align_group = 0,
                            .source = {0x0701},
                            .delay_request_us = 0,
                            .delay = 19,
                            .refused = false};
        bench.hear_coordinator(*state);
        bench.run_for(755 * ms);
        for (int i = 0; !mad_bridge_is_coordinator(bench.bridge.get()); ++i) {
            REQUIRE(i < 2000);
            hear_both(old_id);
            bench.run_for(1 * ms);
        }
        for (int i = 0; i < 4; ++i) {
            hear_both(own_id);
            bench.run_for(500 * ms);
        }
        REQUIRE(bench.held().route_count == 1);
        REQUIRE_FALSE(bench.held().routes[0].refused);
        REQUIRE_FALSE(has_fault());
    }

    /**
     * Delivers a BRIDGE message from each of the other two.
     *
     * @param follows Which coordinator they follow.
     */
    void hear_both(mad_bridge_id follows) {
        if (has_source) {
            bench.hear_audio_card(peer_id, follows, is_source_enabled);
        }
        bench.hear_audio_card(third_id, follows, is_dest_enabled);
    }

    /**
     * Lets seconds pass, and has the input reported in each.
     *
     * @param seconds How many.
     * @param status Its INPUT_STATUS.
     */
    void report(int seconds, mad_input_status status) {
        for (int i = 0; i < seconds; ++i) {
            for (int j = 0; j < 4; ++j) {
                hear_both(own_id);
                bench.run_for(250 * ms);
            }
            bench.hear_report(third_id, 0x0702,
                              {.input = 1,
                               .status = status,
                               .source = {0x0701},
                               .late_count = 0,
                               .lost_count = 0,
                               .margin_us = 0});
        }
        hear_both(own_id);
        bench.run_for(100 * ms);
    }

    /**
     * Whether the receiving card is shown to have an input without its stream.
     *
     * @return Whether it is.
     */
    [[nodiscard]] bool has_fault() const {
        REQUIRE((bench.held().cards[0].faults & no_stream) == 0);
        return (bench.held().cards[1].faults & no_stream) != 0;
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A report about two inputs}
 * @WHEN{It is written as a message and read again}
 * @THEN{Nothing has changed, and a damaged message is not read}
 * @END_SCENARIO
 */
TEST_CASE("A REPORT message is read as it was written") {
    GIVEN("a report about two inputs") {
        mad_card_report report{};
        report.card.value = 0x0102;
        report.audio.count = 2;
        report.audio.inputs[0] = {.input = 1,
                                  .status = MAD_INPUT_FRAMES_LATE,
                                  .source = {0x0304},
                                  .late_count = 0x0506,
                                  .lost_count = 0x0708,
                                  .margin_us = 0};
        report.audio.inputs[1] = {.input = 15,
                                  .status = MAD_INPUT_NORMAL,
                                  .source = {0x090A},
                                  .late_count = 0,
                                  .lost_count = 0,
                                  .margin_us = 0x0B0C};

        WHEN("it is written") {
            Frame frame(MAD_CONTROL_FRAME_MAX);
            frame.resize(mad_write_report_frame(&report, own_id, frame.data()));

            THEN("its bytes are those of the specification") {
                const Frame body(frame.begin() + 22, frame.end());
                REQUIRE(frame[16] == 7);
                REQUIRE(frame[20] == 0);
                REQUIRE(frame[21] == 24);
                REQUIRE(body == Frame{0x01, 0x02, 2,    0,    //
                                      1,    2,    0x03, 0x04, //
                                      0x05, 0x06, 7,    8,    //
                                      0,    0,                //
                                      15,   0,    0x09, 0x0A, //
                                      0,    0,    0,    0,    //
                                      0x0B, 0x0C});
            }

            THEN("it can be read") {
                mad_card_report result{};
                REQUIRE(mad_read_report(frame.data() + 22, 24, &result));
                REQUIRE(result.card.value == 0x0102);
                REQUIRE(result.audio.count == 2);
                const mad_input_report &first = result.audio.inputs[0];
                REQUIRE(first.input == 1);
                REQUIRE(first.status == MAD_INPUT_FRAMES_LATE);
                REQUIRE(first.source.value == 0x0304);
                REQUIRE(first.late_count == 0x0506);
                REQUIRE(first.lost_count == 0x0708);
                REQUIRE(result.audio.inputs[1].margin_us == 0x0B0C);
            }

            THEN("it is not read if its size or an input is wrong") {
                mad_card_report result{};
                REQUIRE_FALSE(mad_read_report(frame.data() + 22, 3, &result));
                REQUIRE_FALSE(mad_read_report(frame.data() + 22, 23, &result));
                REQUIRE_FALSE(mad_read_report(frame.data() + 22, 14, &result));
                frame[36] = 0;
                REQUIRE_FALSE(mad_read_report(frame.data() + 22, 24, &result));
                frame[36] = 16;
                REQUIRE_FALSE(mad_read_report(frame.data() + 22, 24, &result));
            }
        }
    }

    GIVEN("a message with more entries than a card has inputs") {
        constexpr std::size_t size = 4 + 10 * (MAD_INPUTS_MAX + 1);
        Frame body(size);
        body[2] = MAD_INPUTS_MAX + 1;
        for (std::size_t at = 4; at < size; at += 10) {
            body[at] = 1;
        }

        THEN("it is not read") {
            mad_card_report result{};
            REQUIRE_FALSE(mad_read_report(body.data(), size, &result));
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose card has an input with a route}
 * @WHEN{Time passes}
 * @THEN{It reports to every bridge once a second how that input is doing}
 * @END_SCENARIO
 */
TEST_CASE("A bridge reports once a second") {
    GIVEN("a bridge whose card is running") {
        Panel panel;

        WHEN("its card has an input with a route") {
            panel.bench.audio_report.count = 1;
            panel.bench.audio_report.inputs[0] = {.input = 3,
                                                  .status =
                                                      MAD_INPUT_FRAMES_LOST,
                                                  .source = {peer_handle},
                                                  .late_count = 1,
                                                  .lost_count = 2,
                                                  .margin_us = 3};
            panel.run_for(5 * second);

            THEN("it sends what its audio says") {
                const auto reports = reports_from(panel.bench);
                REQUIRE(reports.size() == 5);
                REQUIRE(reports[0].card.value == own_handle);
                REQUIRE(reports[0].audio.count == 1);
                REQUIRE(reports[0].audio.inputs[0].input == 3);
                REQUIRE(reports[0].audio.inputs[0].lost_count == 2);
            }

            THEN("it sends nothing without a link, nor late") {
                panel.bench.sent.clear();
                mad_bridge_set_link(panel.bench.bridge.get(), {panel.bench.now},
                                    false);
                panel.bench.run_for(1500 * ms);
                REQUIRE(reports_from(panel.bench).empty());
                mad_bridge_set_link(panel.bench.bridge.get(), {panel.bench.now},
                                    true);
                panel.bench.run_for(10 * ms);
                REQUIRE(reports_from(panel.bench).empty());
            }
        }

        WHEN("its card has no routes") {
            panel.run_for(5 * second);

            THEN("it sends no reports") {
                REQUIRE(reports_from(panel.bench).empty());
            }
        }
    }

    GIVEN("two bridges that start at the same time") {
        const auto first_report = [](std::uint32_t seed) {
            const auto bridge = std::make_unique<mad_bridge>();
            const mad_bridge_config config{own_id, seed, {}};
            REQUIRE(mad_bridge_start(bridge.get(), sizeof *bridge, {0},
                                     &config) == bridge.get());
            return bridge->streams.due.ns;
        };

        THEN("they report at different times") {
            REQUIRE(first_report(1) != first_report(2));
            REQUIRE(first_report(1) < second);
            REQUIRE(first_report(2) < second);
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A controller, and a card on another bridge with a route}
 * @WHEN{That bridge sends a REPORT}
 * @THEN{The controller can read it in the Host registers}
 * @END_SCENARIO
 */
TEST_CASE("Controllers can read how every input is doing") {
    GIVEN("a controller that has selected an input of another card") {
        Panel panel;
        panel.state->route_count = 1;
        panel.state->routes[0] = {.dest = {peer_handle},
                                  .input = 4,
                                  .align_group = 0,
                                  .source = {own_handle},
                                  .delay_request_us = 0,
                                  .delay = 19,
                                  .refused = false};
        panel.publish();
        panel.run_for(200 * ms);
        panel.write_host(MAD_HOST_REG_ROUTE_DEST, {peer_handle, 4});
        const mad_input_report entry = {.input = 4,
                                        .status = MAD_INPUT_FRAMES_LATE,
                                        .source = {own_handle},
                                        .late_count = 11,
                                        .lost_count = 12,
                                        .margin_us = 13};

        WHEN("nothing has been reported") {
            THEN("everything reads 0") {
                REQUIRE(panel.read_host(MAD_HOST_REG_INPUT_STATUS) == 0);
                REQUIRE(panel.read_host(MAD_HOST_REG_LATE_COUNT) == 0);
            }
        }

        WHEN("the card's bridge reports") {
            panel.bench.hear_report(peer_id, peer_handle, entry);

            THEN("the controller reads what it said") {
                REQUIRE(panel.read_host(MAD_HOST_REG_INPUT_STATUS) ==
                        MAD_INPUT_FRAMES_LATE);
                REQUIRE(panel.read_host(MAD_HOST_REG_LATE_COUNT) == 11);
                REQUIRE(panel.read_host(MAD_HOST_REG_LOST_COUNT) == 12);
                REQUIRE(panel.read_host(MAD_HOST_REG_MARGIN) == 13);
            }

            THEN("that says nothing about a new source") {
                panel.state->routes[0].source.value = peer_handle;
                panel.publish();
                panel.run_for(200 * ms);
                REQUIRE(panel.read_host(MAD_HOST_REG_INPUT_STATUS) == 0);
                REQUIRE(panel.read_host(MAD_HOST_REG_LATE_COUNT) == 0);
            }

            THEN("it is forgotten when the system is turned off and on") {
                panel.state->on = false;
                panel.publish();
                panel.run_for(200 * ms);
                panel.state->on = true;
                panel.publish();
                panel.run_for(200 * ms);
                REQUIRE(panel.bench.bridge->streams.count == 0);
            }

            THEN("a refused route reads as refused at once") {
                panel.state->routes[0].refused = true;
                panel.publish();
                panel.run_for(200 * ms);
                REQUIRE(panel.read_host(MAD_HOST_REG_INPUT_STATUS) ==
                        MAD_INPUT_REFUSED);
            }
        }

        WHEN("another bridge reports about that card") {
            panel.bench.hear_report(old_id, peer_handle, entry);

            THEN("it is ignored") {
                REQUIRE(panel.read_host(MAD_HOST_REG_LATE_COUNT) == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that knows how as many inputs are doing as it has room for}
 * @WHEN{The routes change, and others are reported}
 * @THEN{There is room for those, because it forgets what has no route}
 * @END_SCENARIO
 */
TEST_CASE("Reports about old routes make room for new ones") {
    GIVEN("a state with as many routes as there can be, all reported") {
        constexpr std::size_t cards = MAD_ROUTES_MAX / MAD_INPUTS_MAX + 1;
        const auto bridge_of = [](std::size_t card) {
            return mad_bridge_id{
                {0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(card)}};
        };
        const auto state = make_state({5, 1, old_id}, 111);
        for (std::size_t i = 0; i < 2 * cards; ++i) {
            add_card(*state, bridge_of(i), 0x0042);
        }
        state->route_count = MAD_ROUTES_MAX;
        const auto route_to = [&](std::size_t first_card) {
            for (std::size_t i = 0; i < MAD_ROUTES_MAX; ++i) {
                const std::size_t card = first_card + i / MAD_INPUTS_MAX;
                state->routes[i] = {
                    .dest = state->cards[card].handle,
                    .input = static_cast<std::uint8_t>(1 + i % MAD_INPUTS_MAX),
                    .align_group = 0,
                    .source = state->cards[0].handle,
                    .delay_request_us = 0,
                    .delay = 19,
                    .refused = false};
            }
        };
        Bench bench;
        const auto report = [&](std::size_t first_card, std::size_t count) {
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t card = first_card + i / MAD_INPUTS_MAX;
                bench.hear_report(bridge_of(card),
                                  state->cards[card].handle.value,
                                  {.input = state->routes[i].input,
                                   .status = MAD_INPUT_NORMAL,
                                   .source = state->routes[i].source,
                                   .late_count = 0,
                                   .lost_count = 0,
                                   .margin_us = 0});
            }
        };
        const mad_streams &known = bench.bridge->streams;
        route_to(0);
        bench.hear_coordinator(*state);
        report(0, MAD_ROUTES_MAX);
        REQUIRE(known.count == MAD_ROUTES_MAX);

        WHEN("the same inputs are reported again") {
            report(0, MAD_ROUTES_MAX);

            THEN("nothing is forgotten") {
                REQUIRE(known.count == MAD_ROUTES_MAX);
            }
        }

        WHEN("all routes but one go to other cards") {
            const mad_state_route kept = state->routes[0];
            route_to(cards);
            state->routes[MAD_ROUTES_MAX - 1] = kept;
            ++state->version.change;
            bench.hear_coordinator(*state);
            report(cards, 1);

            THEN("only the new input and the one that stayed are known") {
                REQUIRE(known.count == 2);
                REQUIRE(known.inputs[0].card.value == kept.dest.value);
                REQUIRE(known.inputs[1].card.value ==
                        state->cards[cards].handle.value);
                report(cards, MAD_ROUTES_MAX - 1);
                REQUIRE(known.count == MAD_ROUTES_MAX);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is not the coordinator}
 * @WHEN{An input is reported not to receive for more than 5 s}
 * @THEN{The bridge only counts that if it should be receiving, so that it
 * raises no fault too early if it becomes the coordinator}
 * @END_SCENARIO
 */
TEST_CASE("Every bridge knows which bad reports count") {
    GIVEN("a bridge that follows a coordinator, and a route") {
        Panel panel;
        panel.state->route_count = 1;
        panel.state->routes[0] = {.dest = {peer_handle},
                                  .input = 1,
                                  .align_group = 0,
                                  .source = {peer_handle},
                                  .delay_request_us = 0,
                                  .delay = 19,
                                  .refused = false};
        panel.publish();
        const auto report = [&](bool is_enabled) {
            for (int i = 0; i < 7; ++i) {
                panel.bench.hear_audio_card(peer_id, old_id, is_enabled);
                panel.bench.hear_report(peer_id, peer_handle,
                                        {.input = 1,
                                         .status = MAD_INPUT_NO_FRAMES,
                                         .source = {peer_handle},
                                         .late_count = 0,
                                         .lost_count = 0,
                                         .margin_us = 0});
                panel.run_for(1 * second);
            }
            REQUIRE(panel.bench.bridge->streams.count == 1);
            return panel.bench.bridge->streams.inputs[0];
        };

        WHEN("the card is enabled") {
            THEN("they count") { REQUIRE(report(true).is_failing); }
        }

        WHEN("the card is disabled") {
            THEN("they do not") {
                const mad_known_input known = report(false);
                REQUIRE_FALSE(known.is_failing);
                REQUIRE(known.bad_since.ns == MAD_NEVER);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator, and a route between two other cards}
 * @WHEN{The receiving one reports for 5 s that something is wrong}
 * @THEN{The coordinator shows a fault, until the stream arrives again or does
 * not have to}
 * @END_SCENARIO
 */
TEST_CASE("An input without its stream is a fault after 5 s") {
    GIVEN("a coordinator, and a route between two other cards") {
        Pair pair;

        WHEN("all is well") {
            pair.report(8, MAD_INPUT_NORMAL);

            THEN("there is no fault") { REQUIRE_FALSE(pair.has_fault()); }
        }

        WHEN("bad reports go on for less than 5 s") {
            pair.report(5, MAD_INPUT_NO_FRAMES);
            REQUIRE_FALSE(pair.has_fault());

            THEN("a good one makes the time start again") {
                pair.report(1, MAD_INPUT_NORMAL);
                pair.report(5, MAD_INPUT_NO_FRAMES);
                REQUIRE_FALSE(pair.has_fault());
                pair.report(1, MAD_INPUT_NO_FRAMES);
                REQUIRE(pair.has_fault());
            }
        }

        WHEN("bad reports go on for longer") {
            pair.report(5, MAD_INPUT_FRAMES_LATE);
            pair.report(2, MAD_INPUT_NO_FRAMES);
            REQUIRE(pair.has_fault());

            THEN("the state changes only once") {
                const std::uint16_t change = pair.bench.held().version.change;
                pair.report(4, MAD_INPUT_NO_FRAMES);
                REQUIRE(pair.has_fault());
                REQUIRE(pair.bench.held().version.change == change);
            }

            THEN("a good report clears the fault") {
                pair.report(1, MAD_INPUT_NORMAL);
                REQUIRE_FALSE(pair.has_fault());
            }

            THEN("disabling the source clears it, and time starts again") {
                pair.is_source_enabled = false;
                pair.report(1, MAD_INPUT_NO_FRAMES);
                REQUIRE_FALSE(pair.has_fault());
                pair.report(8, MAD_INPUT_NO_FRAMES);
                REQUIRE_FALSE(pair.has_fault());
                pair.is_source_enabled = true;
                pair.report(5, MAD_INPUT_NO_FRAMES);
                REQUIRE_FALSE(pair.has_fault());
                pair.report(1, MAD_INPUT_NO_FRAMES);
                REQUIRE(pair.has_fault());
            }

            THEN("disabling the card that receives clears it") {
                pair.is_dest_enabled = false;
                pair.report(1, MAD_INPUT_NO_FRAMES);
                REQUIRE_FALSE(pair.has_fault());
            }

            THEN("it needs no further report to be cleared") {
                pair.is_dest_enabled = false;
                pair.hear_both(own_id);
                pair.bench.run_for(100 * ms);
                REQUIRE_FALSE(pair.has_fault());
            }
        }

        WHEN("the card's own bridge says that there is such a fault") {
            const std::uint16_t change = pair.bench.held().version.change;
            pair.bench.hear_audio_card(third_id, own_id, true, no_stream);
            pair.bench.run_for(100 * ms);

            THEN("that changes nothing") {
                REQUIRE_FALSE(pair.has_fault());
                REQUIRE(pair.bench.held().version.change == change);
            }
        }

        WHEN("the source is unplugged") {
            pair.has_source = false;
            pair.report(9, MAD_INPUT_NO_FRAMES);

            THEN("there is no fault") {
                REQUIRE_FALSE(pair.bench.held().cards[0].present);
                REQUIRE_FALSE(pair.has_fault());
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
