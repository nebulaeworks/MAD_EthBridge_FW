/**
 * @file
 * Questions about several simulated bridges at once.
 */

#pragma once

#include <span>

#include "mad_sim/node.h"

namespace mad::sim {

/**
 * The coordinator that a group of bridges agrees on.
 *
 * @param nodes The bridges.
 * @return The one that they all follow, itself included, or nullptr if they
 * do not agree.
 */
Node *agreed_coordinator(std::span<Node *const> nodes);

/**
 * Whether a group of bridges works as one system: they agree on the
 * coordinator, are all synchronised with one clock, and have the same
 * shared state in effect, with no change waiting.
 *
 * @param nodes The bridges.
 * @return Whether that is so.
 */
bool is_one_system(std::span<Node *const> nodes);

} // namespace mad::sim
