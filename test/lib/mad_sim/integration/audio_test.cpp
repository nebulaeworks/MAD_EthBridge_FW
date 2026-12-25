/**
 * @file
 * @test
 * What cards receive while a system plays. Every sample says which card sent it
 * and when, so these tests see exactly what arrives where. The key tests that
 * are mentioned are those in section 11 of the transport specification.
 */

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "stage.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_audio Audio
 * @ingroup mad_sim_test_integration
 * @{
 */

/**
 * @START_SCENARIO
 * @GIVEN{Bridges that take as long over every frame as they say they may}
 * @WHEN{They play at different sample rates}
 * @THEN{Every input receives its source without a gap, with exactly the delay
 * in the shared state, and no frame is late}
 * @END_SCENARIO
 */
TEST_CASE("Every sample arrives with the delay in use") {
    // Both 44.1 and 48 kHz are common to all cards. The highest rate is used.
    const auto highest =
        GENERATE(MAD_RATE_48000, MAD_RATE_176400, MAD_RATE_384000);

    GIVEN("three bridges whose cards send and receive") {
        Stage stage(1, {both_ways, both_ways, both_ways},
                    MAD_RATE_44100 | MAD_RATE_48000 | highest);
        stage.start();

        WHEN("they play for half a second") {
            stage.simulation.run_for(500ms);

            THEN("every input has its source, and nothing else") {
                const mad_state &state = stage.nodes[0]->state();
                REQUIRE(state.rate == mad_rates_highest(highest));
                REQUIRE(state.route_count == 6);
                for (std::size_t i = 0; i < state.route_count; ++i) {
                    const mad_state_route &route = state.routes[i];
                    const mad_state_card *source =
                        mad_state_find_handle(&state, route.source);
                    REQUIRE(source != nullptr);
                    const std::size_t dest = stage.index_of(route.dest);
                    REQUIRE(plays_only(stage.heard(dest, route.input),
                                       source->card.id, route.delay));
                    const mad_input_report report =
                        stage.report(dest, route.input);
                    REQUIRE(report.status == MAD_INPUT_NORMAL);
                    REQUIRE(report.late_count == 0);
                    REQUIRE(report.lost_count == 0);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A source and a sink}
 * @WHEN{Frames are lost on the way}
 * @THEN{The sink gets silence in their place, and the samples around them are
 * not affected}
 * @END_SCENARIO
 */
TEST_CASE("Lost frames are replaced with silence") {
    GIVEN("a source, and a sink whose cable loses one frame in a hundred") {
        System system(1, 0);
        system.has_audio = true;
        Node &source = system.add(10, system.network);
        Node &sink =
            system.add(20, system.network, {.lost_per_million = 10'000});
        source.insert_card({.id = first_card, .caps = MAD_CAP_AUDIO_SOURCE});
        sink.insert_card({.id = first_card + 1, .caps = MAD_CAP_AUDIO_SINK});
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes, 20s));
        system.simulation.run_for(2s);
        Recording &recording = sink.card()->recording(1);
        recording.clear();

        WHEN("they play until the sink has reported twice") {
            const auto last = [&] {
                return sink.bridge().reports.own.audio.inputs[0];
            };
            const auto wait_for_report = [&] {
                const std::uint16_t before = last().lost_count;
                REQUIRE(system.wait_until(
                            [&] { return last().lost_count != before; }, 2s) <=
                        2s);
                return last().lost_count;
            };
            const int first = wait_for_report();
            recording.clear();
            const int counted = wait_for_report() - first;

            THEN("each gap is as long as the frames that are missing") {
                const std::vector<Run> &runs = recording.runs();
                REQUIRE(is_clean(runs, first_card, {19}));
                int gaps = 0;
                for (std::size_t i = 1; i + 1 < runs.size(); ++i) {
                    if (runs[i].kind == Run::Kind::silence) {
                        REQUIRE(runs[i].count % 6 == 0);
                        gaps += static_cast<int>(runs[i].count / 6);
                    }
                }
                // About 80 frames are lost in a second. The report looks back
                // 20 ms further than the recording.
                REQUIRE(gaps > 40);
                REQUIRE(counted > gaps - 10);
                REQUIRE(counted < gaps + 10);
                REQUIRE(last().status == MAD_INPUT_FRAMES_LOST);
                REQUIRE(last().late_count == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system that plays}
 * @WHEN{One of its bridges is unplugged and comes back}
 * @THEN{The inputs that it feeds are silent meanwhile, and no others are
 * interrupted, whether or not it was coordinator and clock master}
 * @END_SCENARIO
 */
TEST_CASE("Losing a bridge interrupts nobody else") {
    const auto lost = GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{2});

    GIVEN("two sources, and two sinks that play both") {
        Stage stage(1, {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SOURCE,
                        MAD_CAP_AUDIO_SINK, MAD_CAP_AUDIO_SINK});
        stage.start();

        WHEN("one of them is unplugged for three seconds") {
            stage.nodes[lost]->unplug();
            stage.simulation.run_for(3s);
            stage.nodes[lost]->plug_in();
            stage.simulation.run_for(2s);

            THEN("everyone else plays on (key tests 7, 8 and 12)") {
                const std::uint8_t kept = lost == 0 ? 2 : 1;
                const auto kept_card =
                    static_cast<std::uint16_t>(first_card + kept - 1);
                REQUIRE(plays_only(stage.heard(3, kept), kept_card, 19));

                // What it fed is silent meanwhile, and then plays again.
                const std::uint8_t input = lost == 1 ? 2 : 1;
                const std::size_t sink = lost == 2 ? 2 : 3;
                const auto card =
                    static_cast<std::uint16_t>(first_card + input - 1);
                const std::vector<Run> &runs = stage.heard(sink, input);
                REQUIRE(is_clean(runs, card, {19}));
                REQUIRE(silence_in(runs) >= 3 * std::uint64_t{48'000});
                REQUIRE(silence_in(runs) < 4 * std::uint64_t{48'000});
                REQUIRE(runs.back().kind == Run::Kind::audio);
                REQUIRE(runs.back().is_heard);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A system that plays}
 * @WHEN{The switch restarts}
 * @THEN{Every input goes silent, and then has its source back}
 * @END_SCENARIO
 */
TEST_CASE("Audio comes back after the switch restarts") {
    GIVEN("two sources, and a sink that plays both") {
        Stage stage(1, {MAD_CAP_AUDIO_SOURCE, MAD_CAP_AUDIO_SOURCE,
                        MAD_CAP_AUDIO_SINK});
        stage.start();

        WHEN("no bridge has a link for three seconds") {
            stage.unplug();
            stage.simulation.run_for(3s);
            stage.plug_in();
            REQUIRE(stage.settles(stage.nodes, 20s));
            stage.simulation.run_for(1s);

            THEN("both play again by themselves (key test 13)") {
                for (const std::uint8_t input : {1, 2}) {
                    const auto card =
                        static_cast<std::uint16_t>(first_card + input - 1);
                    const std::vector<Run> &runs = stage.heard(2, input);
                    REQUIRE(is_clean(runs, card, {19}));
                    REQUIRE(silence_in(runs) >= 3 * std::uint64_t{48'000});
                    REQUIRE(runs.back().kind == Run::Kind::audio);
                    REQUIRE(runs.back().is_heard);
                    REQUIRE(stage.report(2, input).status == MAD_INPUT_NORMAL);
                }
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
