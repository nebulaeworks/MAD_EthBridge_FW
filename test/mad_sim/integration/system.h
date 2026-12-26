/**
 * @file
 * @test
 * Some bridges on one switch, for the tests that need several.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include "mad_sim/mad_sim.h"

namespace mad::sim::test::integration {

/** The first card's ID. The others follow it. */
inline constexpr std::uint16_t first_card = 0x0101;

/** Every sample rate that MAD has. */
inline constexpr std::uint16_t every_rate =
    MAD_RATE_44100 | MAD_RATE_48000 | MAD_RATE_88200 | MAD_RATE_96000 |
    MAD_RATE_176400 | MAD_RATE_192000 | MAD_RATE_352800 | MAD_RATE_384000;

/**
 * Some bridges on one switch, each with a card, their cables unplugged.
 */
struct System {
    /** The simulated system. */
    Simulation simulation;

    /** The switch. */
    Switch &network;

    /** The bridges, in order of bridge ID. */
    std::vector<Node *> nodes;

    /** Whether audio is simulated in bridges that are added from now on. */
    bool has_audio{};

    /**
     * Adds the bridges and their cards.
     *
     * @param seed Decides everything that is left to chance.
     * @param count How many bridges.
     * @param link How their cables behave.
     */
    System(std::uint64_t seed, std::uint16_t count, LinkConfig link = {})
        : simulation(seed), network(simulation.add_switch()) {
        for (std::uint16_t i = 0; i < count; ++i) {
            add(static_cast<std::uint16_t>(10 * (i + 1)), network, link);
        }
    }

    /**
     * Adds one bridge with a card.
     *
     * @param number Its number, which decides its bridge ID.
     * @param where The switch it is cabled to.
     * @param link How its cable behaves.
     * @param capacity Its CAPACITY.
     * @param rates The sample rates it supports. Its card only supports 48 kHz
     * in any case, unless another one is put in.
     * @return The bridge.
     */
    Node &add(std::uint16_t number, Switch &where, LinkConfig link = {},
              std::uint8_t capacity = 4, std::uint16_t rates = every_rate) {
        NodeConfig config{.id = numbered_bridge_id(number),
                          .link = link,
                          .has_audio = has_audio};
        config.abilities.capacity = capacity;
        config.abilities.rates = rates;
        Node &node = simulation.add_bridge(config, where);
        node.insert_card(
            {.id = static_cast<std::uint16_t>(first_card + nodes.size())});
        nodes.push_back(&node);
        return node;
    }

    /** Plugs in every cable. */
    void plug_in() {
        for (Node *node : nodes) {
            node->plug_in();
        }
    }

    /** Pulls out every cable. */
    void unplug() {
        for (Node *node : nodes) {
            node->unplug();
        }
    }

    /**
     * Lets time pass until something is so.
     *
     * @param condition What to wait for.
     * @param limit The longest to wait.
     * @return How long it took, or a time beyond the limit if it never
     * happened.
     */
    Duration wait_until(const std::function<bool()> &condition,
                        Duration limit) {
        constexpr Duration step = std::chrono::milliseconds(1);
        Duration waited{};
        while (!condition() && waited <= limit) {
            simulation.run_for(step);
            waited += step;
        }
        return waited;
    }

    /**
     * Lets time pass until some bridges have started up together as one
     * system.
     *
     * @param group The bridges.
     * @param limit The longest to wait.
     * @return Whether they have.
     */
    bool starts_up(std::span<Node *const> group,
                   Duration limit = std::chrono::seconds(10)) {
        return wait_until(
                   [&] {
                       return is_one_system(group) &&
                              (group.front()->state().host_status &
                               MAD_HOST_STARTUP_COMPLETE) != 0;
                   },
                   limit) <= limit;
    }

    /**
     * Lets time pass until some bridges have been one system for a second,
     * without a change.
     *
     * @param group The bridges.
     * @param limit The longest to wait.
     * @return Whether they have.
     */
    bool settles(std::span<Node *const> group,
                 Duration limit = std::chrono::seconds(10)) {
        const Time end = simulation.now() + limit;
        while (simulation.now() < end) {
            if (!is_one_system(group)) {
                simulation.run_for(std::chrono::milliseconds(10));
                continue;
            }
            const mad_state_version before = group.front()->state().version;
            simulation.run_for(std::chrono::seconds(1));
            if (is_one_system(group) &&
                mad_state_version_equal(before,
                                        group.front()->state().version)) {
                return true;
            }
        }
        return false;
    }
};

} // namespace mad::sim::test::integration
