#include "mad_sim/simulation.h"

namespace mad::sim {

/**
 *
 */
Trunk::Trunk(Switch &a, Switch &b)
    : a_(a), b_(b), a_port_(a.add_port([this](const Frame &frame) {
          b_.arrive(b_port_, frame);
      })),
      b_port_(b.add_port(
          [this](const Frame &frame) { a_.arrive(a_port_, frame); })) {}

/**
 *
 */
void Trunk::plug_in() {
    a_.set_plugged_in(a_port_, true);
    b_.set_plugged_in(b_port_, true);
}

/**
 *
 */
void Trunk::unplug() {
    a_.set_plugged_in(a_port_, false);
    b_.set_plugged_in(b_port_, false);
}

/**
 *
 */
Simulation::Simulation(std::uint64_t seed, SwitchConfig config)
    : random_(seed) {
    add_switch(config);
}

/**
 *
 */
Node &Simulation::add_bridge(const NodeConfig &config) {
    return add_bridge(config, *switches_.front());
}

/**
 *
 */
Node &Simulation::add_bridge(const NodeConfig &config, Switch &network) {
    return *nodes_.emplace_back(
        std::make_unique<Node>(scheduler_, random_, network, config));
}

/**
 *
 */
Switch &Simulation::add_switch(SwitchConfig config) {
    return *switches_.emplace_back(
        std::make_unique<Switch>(scheduler_, random_, config));
}

/**
 *
 */
Trunk &Simulation::add_trunk(Switch &other) {
    return *trunks_.emplace_back(
        std::make_unique<Trunk>(*switches_.front(), other));
}

/**
 *
 */
mad_bridge_id numbered_bridge_id(std::uint16_t number) {
    return {{0x02, 0x4D, 0x41, 0x44, static_cast<std::uint8_t>(number >> 8),
             static_cast<std::uint8_t>(number & 0xFF)}};
}

} // namespace mad::sim
