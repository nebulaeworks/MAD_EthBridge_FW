/**
 * @file
 * @test
 * What cards receive while the system around them changes: frame sizes, delays,
 * sample rates, and the bridges themselves. The key tests that are mentioned
 * are those in section 11 of the transport specification.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "desk.h"
#include "stage.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_audio_changes Changes to audio
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** The rates of the cards. */
constexpr std::uint16_t two_rates = MAD_RATE_48000 | MAD_RATE_96000;

/**
 * A source, a sink and a controller, which play at 48 kHz.
 */
struct Studio : Stage {
    /** Starts the bridges, and selects the sink's input. */
    Studio()
        : Stage(1, {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK, 0}, two_rates),
          desk(*this, *nodes[2]) {
        plug_in();
        REQUIRE(starts_up(nodes, 20s));
        REQUIRE(settles(nodes));
        const mad_state &state = nodes[0]->state();
        REQUIRE(state.route_count == 1);
        sink = state.routes[0].dest.value;
        source = state.routes[0].source.value;
        REQUIRE(desk.set_host(MAD_HOST_REG_RATE_REQUEST, 480) ==
                MAD_RESULT_SUCCESS);
        REQUIRE(settles(nodes));
        REQUIRE(desk.write(MAD_HOST_HANDLE, MAD_HOST_REG_ROUTE_DEST,
                           {sink, 1}) == MAD_RESULT_SUCCESS);
        forget();
    }

    /**
     * Writes a Host register, and lets the change take effect.
     *
     * @param address The register.
     * @param value What to write.
     */
    void change(mad_host_register address, std::uint16_t value) {
        REQUIRE(desk.set_host(address, value) == MAD_RESULT_SUCCESS);
        simulation.run_for(500ms);
    }

    /**
     * The delay of the only route.
     *
     * @return The delay, in samples.
     */
    [[nodiscard]] std::uint32_t delay() const {
        return nodes[0]->state().routes[0].delay;
    }

    /**
     * Whether the sink has an input that does not receive its stream.
     *
     * @return Whether the shared state says so.
     */
    [[nodiscard]] bool has_fault() const {
        const mad_state_card *card =
            mad_state_find_handle(&nodes[0]->state(), {sink});
        REQUIRE(card != nullptr);
        return (card->faults >> unsigned{MAD_FAULT_NO_STREAM} & 1U) != 0;
    }

    /** The controller. */
    Desk desk;

    /** The handles of the cards. */
    std::uint16_t source{};
    std::uint16_t sink{};
};

/**
 * Whether an input plays one card at the moment.
 *
 * @param runs What it has received.
 * @param card The ID of that card.
 * @param delay The delay that its samples have to have.
 * @return Whether it does.
 */
bool now_plays(const std::vector<Run> &runs, std::uint16_t card,
               std::uint32_t delay) {
    const Run &last = runs.back();
    return last.kind == Run::Kind::audio && last.card == card &&
           last.delay == delay && last.is_heard && last.count > 1000;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A source, a sink and a controller}
 * @WHEN{The controller changes the frame size, the delay or the rate}
 * @THEN{The sink only ever receives the right samples or silence, and plays
 * with the new delay}
 * @END_SCENARIO
 */
TEST_CASE("Changes during playback cause no noise") {
    GIVEN("a source and a sink that play at 48 kHz") {
        Studio studio;
        REQUIRE(studio.delay() == 19);

        WHEN("the frame size is made as small as it can be, and reset") {
            studio.change(MAD_HOST_REG_SIZE_REQUEST, 1);
            const std::uint32_t shorter = studio.delay();
            REQUIRE(shorter < 19);
            REQUIRE(now_plays(studio.heard(1), first_card, shorter));
            studio.change(MAD_HOST_REG_SIZE_REQUEST, 0);

            THEN("it plays on with little silence (key tests 5 and 6)") {
                const std::vector<Run> &runs = studio.heard(1);
                REQUIRE(is_clean(runs, first_card, {19, shorter}));
                REQUIRE(now_plays(runs, first_card, 19));
                // Two frames of the default size for each of the two changes.
                REQUIRE(silence_in(runs) <= 24);
            }
        }

        WHEN("the delay is set to 1 ms") {
            studio.change(MAD_HOST_REG_DELAY_REQUEST, 1000);

            THEN("it is 48 samples") {
                const std::vector<Run> &runs = studio.heard(1);
                REQUIRE(is_clean(runs, first_card, {19, 48}));
                REQUIRE(now_plays(runs, first_card, 48));
            }
        }

        WHEN("the delay is set to less than the frames need") {
            studio.change(MAD_HOST_REG_DELAY_REQUEST, 100);
            studio.simulation.run_for(2s);

            THEN("there is silence, and the controller can see why") {
                const std::vector<Run> &runs = studio.heard(1);
                REQUIRE(is_clean(runs, first_card, {19, 5}));
                REQUIRE(runs.back().kind == Run::Kind::silence);
                REQUIRE(studio.desk.host(MAD_HOST_REG_INPUT_STATUS) ==
                        MAD_INPUT_FRAMES_LATE);
                REQUIRE(studio.desk.host(MAD_HOST_REG_LATE_COUNT) > 1000);
                REQUIRE(studio.desk.host(MAD_HOST_REG_LOST_COUNT) == 0);
                REQUIRE(studio.desk.host(MAD_HOST_REG_MARGIN) == 0);
            }

            THEN("it plays again once that is undone") {
                studio.change(MAD_HOST_REG_DELAY_REQUEST, 0);
                REQUIRE(now_plays(studio.heard(1), first_card, 19));
            }
        }

        WHEN("the sample rate is changed") {
            studio.change(MAD_HOST_REG_RATE_REQUEST, 960);
            studio.simulation.run_for(1500ms);

            THEN("it plays at the new one, and no frame counts as lost") {
                REQUIRE(studio.nodes[1]->state().rate == 960);
                const std::vector<Run> &runs = studio.heard(1);
                REQUIRE(is_clean(runs, first_card, {19, studio.delay()}));
                REQUIRE(now_plays(runs, first_card, studio.delay()));
                REQUIRE(studio.report(1).status == MAD_INPUT_NORMAL);
                REQUIRE(studio.report(1).lost_count == 0);
                REQUIRE(studio.report(1).late_count == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A source, a sink and a controller}
 * @WHEN{The stream stops, because its source has gone or is broken}
 * @THEN{The controller is told about a fault only if the source is still there}
 * @END_SCENARIO
 */
TEST_CASE("A stream that stops is only a fault if its source is there") {
    GIVEN("a source and a sink that play") {
        Studio studio;
        const std::size_t before = studio.desk.told();
        constexpr std::uint16_t reason = MAD_FAULT_NO_STREAM;

        WHEN("the source is unplugged") {
            studio.nodes[0]->unplug();
            studio.simulation.run_for(9s);

            THEN("that is all that the controller is told (key test 17)") {
                REQUIRE(studio.desk.count(before, MAD_EVENT_CARD_REMOVED,
                                          studio.source, 0) == 1);
                REQUIRE(studio.desk.count(before, MAD_EVENT_CARD_FAULT,
                                          studio.sink, reason) == 0);
                REQUIRE(studio.heard(1).back().kind == Run::Kind::silence);
            }
        }

        WHEN("the source is there but sends nothing") {
            studio.nodes[0]->break_audio(true);
            studio.simulation.run_for(8s);

            THEN("the controller is told once, and it ends with the cause") {
                REQUIRE(studio.has_fault());
                REQUIRE(studio.desk.count(before, MAD_EVENT_CARD_FAULT,
                                          studio.sink, reason) == 1);
                REQUIRE(studio.desk.host(MAD_HOST_REG_INPUT_STATUS) ==
                        MAD_INPUT_NO_FRAMES);
                studio.nodes[0]->break_audio(false);
                studio.simulation.run_for(3s);
                REQUIRE_FALSE(studio.has_fault());
                REQUIRE(now_plays(studio.heard(1), first_card, 19));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system that plays}
 * @WHEN{Another bridge or a whole system joins it}
 * @THEN{A single bridge disturbs nothing. If shared time jumps, cards are muted
 * until their clocks are in line with it, and then play on}
 * @END_SCENARIO
 */
TEST_CASE("Joining systems play nothing out of place") {
    GIVEN("a system that plays") {
        Stage stage(
            1, {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK, MAD_CAP_AUDIO_SINK});
        stage.start();

        WHEN("a bridge with a lower ID starts next to them") {
            Node &joining = stage.add(5, stage.network);
            joining.plug_in();
            stage.simulation.run_for(4s);

            THEN("they play on (key test 9)") {
                REQUIRE(plays_only(stage.heard(1), first_card, 19));
                REQUIRE(plays_only(stage.heard(2), first_card, 19));
            }
        }
    }

    GIVEN("two systems that play, with different clocks") {
        // The smaller one has the lower IDs, so its clock will win.
        System system(1, 0);
        system.has_audio = true;
        Switch &other = system.simulation.add_switch();
        Trunk &trunk = system.simulation.add_trunk(system.network);
        Trunk &second = system.simulation.add_trunk(other);
        const auto add = [&](std::uint16_t number, Switch &where,
                             std::uint16_t caps) {
            Node &node = system.add(number, where);
            node.insert_card({.id = static_cast<std::uint16_t>(
                                  first_card + system.nodes.size() - 1),
                              .caps = caps,
                              .input_count = 0x0202});
        };
        add(10, other, MAD_CAP_AUDIO_SOURCE);
        add(20, other, MAD_CAP_AUDIO_SINK);
        add(30, system.network, MAD_CAP_AUDIO_SOURCE);
        add(40, system.network, MAD_CAP_AUDIO_SINK);
        add(50, system.network, MAD_CAP_AUDIO_SINK);
        system.plug_in();
        const std::span<Node *const> all(system.nodes);
        REQUIRE(system.starts_up(all.first(2)));
        REQUIRE(system.starts_up(all.last(3)));
        REQUIRE(system.settles(all.first(2)));
        REQUIRE(system.settles(all.last(3)));
        Recording &small = system.nodes[1]->card()->recording(1);
        Recording &large = system.nodes[4]->card()->recording(1);
        small.clear();
        large.clear();

        WHEN("they are joined") {
            const Time joined = system.simulation.now();
            trunk.plug_in();
            second.plug_in();
            REQUIRE(system.settles(all, 20s));

            THEN("the clocks that change do so in silence (key test 10)") {
                const std::vector<Run> &runs = large.runs();
                REQUIRE(is_clean(runs, first_card + 2, {19}));
                REQUIRE(now_plays(runs, first_card + 2, 19));
                // The clocks were stopped once, with the card muted.
                std::ptrdiff_t restarts = 0;
                for (std::size_t i = 1; i < runs.size(); ++i) {
                    const Run &before = runs[i - 1];
                    if (before.first + before.count != runs[i].first) {
                        ++restarts;
                        REQUIRE_FALSE(before.is_heard);
                        REQUIRE_FALSE(runs[i].is_heard);
                        REQUIRE(runs[i].from > joined);
                    }
                }
                REQUIRE(restarts == 1);
            }

            THEN("the others run on") {
                const std::vector<Run> &runs = small.runs();
                for (std::size_t i = 1; i < runs.size(); ++i) {
                    REQUIRE(runs[i - 1].first + runs[i - 1].count ==
                            runs[i].first);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A controller that also sends and receives audio, such as one with a
 * microphone and a headphone socket}
 * @WHEN{It gives commands while it plays}
 * @THEN{Neither disturbs the other}
 * @END_SCENARIO
 */
TEST_CASE("A controller can have audio of its own") {
    GIVEN("a source, a sink, and a controller that is both") {
        Stage stage(1, {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SINK, 0});
        Desk desk(stage, *stage.nodes[2], both_ways);
        constexpr std::uint16_t desk_card = 0x0C01;
        stage.start();
        const mad_state &state = stage.nodes[0]->state();
        const auto handle_of = [&](std::size_t index) {
            const mad_state_card *card = mad_state_find_card(
                &state, stage.nodes[index]->bridge().config.id);
            REQUIRE(card != nullptr);
            return card->handle.value;
        };

        WHEN("it routes both sources to both sinks, and changes a volume") {
            for (const std::size_t dest : {std::size_t{1}, std::size_t{2}}) {
                REQUIRE(desk.route(handle_of(0), handle_of(dest), 1) ==
                        MAD_ROUTE_DONE);
                REQUIRE(desk.route(handle_of(2), handle_of(dest), 2) ==
                        MAD_ROUTE_DONE);
            }
            stage.simulation.run_for(1s);
            stage.forget();
            REQUIRE(desk.write(handle_of(1), MAD_REG_GAIN_L,
                               {0x0123, 0x0123}) == MAD_RESULT_SUCCESS);
            REQUIRE(desk.list_cards().size() == 3);
            stage.simulation.run_for(500ms);

            THEN("everyone hears both, without a gap") {
                for (const std::size_t dest :
                     {std::size_t{1}, std::size_t{2}}) {
                    REQUIRE(plays_only(stage.heard(dest, 1), first_card, 19));
                    REQUIRE(plays_only(stage.heard(dest, 2), desk_card, 19));
                }
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
