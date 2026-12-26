/**
 * @file
 * @test
 * Bridges with audio, for the tests that look at what cards receive. How long a
 * real bridge takes, and how accurate its clocks are, can only be measured on
 * hardware. Here every bridge takes exactly as long as it says it may.
 */

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "system.h"

namespace mad::sim::test::integration {

/** What a card says that both sends and receives. */
inline constexpr std::uint16_t both_ways =
    MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;

/**
 * Some bridges on one switch, whose cards send and receive audio.
 */
struct Stage : System {
    /**
     * Adds the bridges, each with a card that has two inputs. The cards' IDs
     * count up from first_card.
     *
     * @param seed Decides everything that is left to chance.
     * @param caps What each card says it can do.
     * @param rates The sample rates that every card supports.
     */
    Stage(std::uint64_t seed, const std::vector<std::uint16_t> &caps,
          std::uint16_t rates = MAD_RATE_48000)
        : System(seed, 0) {
        has_audio = true;
        for (std::size_t i = 0; i < caps.size(); ++i) {
            Node &node = add(static_cast<std::uint16_t>(10 * (i + 1)), network);
            node.insert_card({.id = static_cast<std::uint16_t>(first_card + i),
                              .caps = caps[i],
                              .rates = rates,
                              .input_count = 0x0202});
        }
    }

    /** Starts the bridges, and lets them play for a while. */
    void start() {
        plug_in();
        REQUIRE(starts_up(nodes));
        REQUIRE(settles(nodes));
        forget();
    }

    /** Clears every recording. */
    void forget() {
        for (Node *node : nodes) {
            for (std::uint8_t input = 1; input <= 2; ++input) {
                if (node->card() != nullptr) {
                    node->card()->recording(input).clear();
                }
            }
        }
    }

    /**
     * Finds the bridge that a card is in.
     *
     * @param handle The card's handle.
     * @return Which bridge, from 0.
     */
    [[nodiscard]] std::size_t index_of(mad_handle handle) const {
        const mad_state_card *card =
            mad_state_find_handle(&nodes[0]->state(), handle);
        REQUIRE(card != nullptr);
        const auto found = std::ranges::find_if(nodes, [&](const Node *node) {
            return mad_bridge_id_compare(node->bridge().config.id,
                                         card->bridge) == 0;
        });
        REQUIRE(found != nodes.end());
        return static_cast<std::size_t>(found - nodes.begin());
    }

    /**
     * What an input has received since the recordings were cleared.
     *
     * @param index Which bridge, from 0.
     * @param input Which input of its card, from 1.
     * @return The runs, of which there is at least one.
     */
    [[nodiscard]] const std::vector<Run> &heard(std::size_t index,
                                                std::uint8_t input = 1) const {
        const std::vector<Run> &runs =
            nodes.at(index)->card()->recording(input).runs();
        REQUIRE_FALSE(runs.empty());
        return runs;
    }

    /**
     * What a bridge has last reported about an input of its card.
     *
     * @param index Which bridge, from 0.
     * @param input Which input of its card, from 1.
     * @return The report, which has to exist.
     */
    [[nodiscard]] mad_input_report report(std::size_t index,
                                          std::uint8_t input = 1) const {
        const mad_audio_report &last =
            nodes.at(index)->bridge().reports.own.audio;
        const auto *const end = last.inputs + last.count;
        const auto *const found = std::find_if(
            last.inputs, end, [input](const mad_input_report &entry) {
                return entry.input == input;
            });
        REQUIRE(found != end);
        return *found;
    }
};

/**
 * Whether an input has played one card all the time, with one delay.
 *
 * @param runs What it has received.
 * @param card The ID of that card.
 * @param delay The delay, in samples.
 * @return Whether it has.
 */
inline bool plays_only(const std::vector<Run> &runs, std::uint16_t card,
                       std::uint32_t delay) {
    return runs.size() == 1 && runs[0].kind == Run::Kind::audio &&
           runs[0].card == card && runs[0].delay == delay && runs[0].is_heard;
}

/**
 * Whether an input has received nothing but silence and the samples of one
 * card, with one of some delays.
 *
 * @param runs What it has received.
 * @param card The ID of that card.
 * @param delays The delays, in samples.
 * @return Whether that is so.
 */
inline bool is_clean(const std::vector<Run> &runs, std::uint16_t card,
                     const std::vector<std::uint32_t> &delays) {
    return std::ranges::all_of(runs, [&](const Run &run) {
        return run.kind == Run::Kind::silence ||
               (run.kind == Run::Kind::audio && run.card == card &&
                std::ranges::contains(delays, run.delay));
    });
}

/**
 * How many samples of silence an input has received.
 *
 * @param runs What it has received.
 * @return The number of samples.
 */
inline std::uint64_t silence_in(const std::vector<Run> &runs) {
    std::uint64_t count = 0;
    for (const Run &run : runs) {
        count += run.kind == Run::Kind::silence ? run.count : 0;
    }
    return count;
}

} // namespace mad::sim::test::integration
