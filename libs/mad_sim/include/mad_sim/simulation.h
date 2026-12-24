/**
 * @file
 * Simulation: a whole simulated MAD system.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "mad_sim/node.h"
#include "mad_sim/random.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/switch.h"
#include "mad_sim/time.h"

namespace mad::sim {

/**
 * One switch and the bridges cabled to it. It runs on one thread, and
 * everything that happens follows from the seed, so any run can be
 * repeated exactly.
 */
class Simulation {
  public:
    /**
     * @param seed Decides everything that is left to chance.
     * @param config How the switch behaves.
     */
    explicit Simulation(std::uint64_t seed, SwitchConfig config = {});

    /**
     * Adds a running bridge, with its cable unplugged and no card.
     *
     * @param config What the bridge is.
     * @return The bridge, which lasts as long as the simulation.
     */
    Node &add_bridge(const NodeConfig &config);

    /**
     * Lets time pass.
     *
     * @param duration How long.
     */
    void run_for(Duration duration) { scheduler_.run_for(duration); }

    /**
     * The simulated time.
     *
     * @return The time since the simulation began.
     */
    [[nodiscard]] Time now() const { return scheduler_.now(); }

    /**
     * What has happened to the frames so far.
     *
     * @return The switch's counters.
     */
    [[nodiscard]] const SwitchCounters &counters() const {
        return switch_.counters();
    }

  private:
    /** The simulated time. */
    Scheduler scheduler_;

    /** The source of chance. */
    Random random_;

    /** The switch. */
    Switch switch_;

    /** The bridges, in the order they were added. */
    std::vector<std::unique_ptr<Node>> nodes_;
};

/**
 * A bridge ID that is easy to recognise: a locally administered address
 * that ends in a number.
 *
 * @param number The number.
 * @return The ID. A higher number gives a higher ID.
 */
mad_bridge_id numbered_bridge_id(std::uint16_t number);

} // namespace mad::sim
