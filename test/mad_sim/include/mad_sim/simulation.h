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
 * A cable between two switches, which starts unplugged.
 */
class Trunk {
  public:
    /**
     * Adds a port to each switch.
     *
     * @param a One switch. Must outlive the cable.
     * @param b The other switch. Must outlive the cable.
     */
    Trunk(Switch &a, Switch &b);

    /** The switches refer to the cable, so it cannot be copied or moved. */
    Trunk(const Trunk &) = delete;

    /**
     * The switches refer to the cable, so it cannot be copied or moved.
     *
     * @return Nothing.
     */
    Trunk &operator=(const Trunk &) = delete;

    /** Joins the two switches. */
    void plug_in();

    /** Separates them again. */
    void unplug();

  private:
    /** One switch. */
    Switch &a_;

    /** The other switch. */
    Switch &b_;

    /** The port on the first switch. */
    PortId a_port_;

    /** The port on the other switch. */
    PortId b_port_;
};

/**
 * One or more switches and the bridges cabled to them. It runs on one
 * thread, and everything that happens follows from the seed, so any run can
 * be repeated exactly.
 */
class Simulation {
  public:
    /**
     * @param seed Decides everything that is left to chance.
     * @param config How the first switch behaves.
     */
    explicit Simulation(std::uint64_t seed, SwitchConfig config = {});

    /**
     * Adds a running bridge next to the first switch, with its cable
     * unplugged and no card.
     *
     * @param config What the bridge is.
     * @return The bridge, which lasts as long as the simulation.
     */
    Node &add_bridge(const NodeConfig &config);

    /**
     * Adds a bridge next to another switch.
     *
     * @param config What the bridge is.
     * @param network The switch.
     * @return The bridge, which lasts as long as the simulation.
     */
    Node &add_bridge(const NodeConfig &config, Switch &network);

    /**
     * Adds a switch, which is not connected to any other.
     *
     * @param config How it behaves.
     * @return The switch, which lasts as long as the simulation.
     */
    Switch &add_switch(SwitchConfig config = {});

    /**
     * Lays a cable from the first switch to another one, without plugging
     * it in.
     *
     * @param other The other switch.
     * @return The cable, which lasts as long as the simulation.
     */
    Trunk &add_trunk(Switch &other);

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
     * @return The first switch's counters.
     */
    [[nodiscard]] const SwitchCounters &counters() const {
        return switches_.front()->counters();
    }

  private:
    /** The simulated time. */
    Scheduler scheduler_;

    /** The source of chance. */
    Random random_;

    /** The switches, in the order they were added. */
    std::vector<std::unique_ptr<Switch>> switches_;

    /** The cables between switches. */
    std::vector<std::unique_ptr<Trunk>> trunks_;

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
