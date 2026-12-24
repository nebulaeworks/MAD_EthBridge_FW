#include "mad_sim/simulation.h"

namespace mad::sim {

/**
 *
 */
Simulation::Simulation(std::uint64_t seed, SwitchConfig config)
    : random_(seed), switch_(scheduler_, random_, config) {}

/**
 *
 */
Node &Simulation::add_bridge(const NodeConfig &config) {
    return *nodes_.emplace_back(
        std::make_unique<Node>(scheduler_, random_, switch_, config));
}

/**
 *
 */
mad_bridge_id numbered_bridge_id(std::uint16_t number) {
    return {{0x02, 0x4D, 0x41, 0x44, static_cast<std::uint8_t>(number >> 8),
             static_cast<std::uint8_t>(number & 0xFF)}};
}

} // namespace mad::sim
