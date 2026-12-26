#include "mad_sim/checks.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "state/state.h"

namespace mad::sim {

namespace {

/**
 * Everything in a state, as it would be sent.
 *
 * @param state The state.
 * @return The bytes of all its parts.
 */
std::vector<std::uint8_t> contents(const mad_state &state) {
    std::vector<std::uint8_t> bytes;
    const mad_state_envelope envelope{};
    for (std::uint8_t part = 0; part < mad_state_part_count(&state, nullptr);
         ++part) {
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_state_frame(&state, nullptr, part, &envelope,
                                           frame.data()));
        bytes.append_range(frame);
    }
    return bytes;
}

} // namespace

/**
 *
 */
Node *agreed_coordinator(std::span<Node *const> nodes) {
    const auto coordinator = std::ranges::find_if(nodes, [](const Node *node) {
        return mad_bridge_get_view(&node->bridge()).is_coordinator;
    });
    if (coordinator == nodes.end()) {
        return nullptr;
    }
    const mad_bridge_id id = (*coordinator)->id();
    const bool agreed = std::ranges::all_of(nodes, [&](const Node *node) {
        return mad_bridge_id_compare(
                   mad_bridge_get_view(&node->bridge()).follows, id) == 0;
    });
    return agreed ? *coordinator : nullptr;
}

/**
 *
 */
bool is_one_system(std::span<Node *const> nodes) {
    const Node *coordinator = agreed_coordinator(nodes);
    if (coordinator == nullptr ||
        mad_state_version_is_none(coordinator->state().version)) {
        return false;
    }
    const auto expected = contents(coordinator->state());
    const auto masters = std::ranges::count_if(
        nodes, [](const Node *node) { return node->clock().is_master(); });
    return masters == 1 && std::ranges::all_of(nodes, [&](const Node *node) {
               const mad_bridge &bridge = node->bridge();
               const mad_bridge_view view = mad_bridge_get_view(&bridge);
               return view.is_synchronised && !view.is_state_changing &&
                      node->clock().now().ns == coordinator->clock().now().ns &&
                      contents(node->state()) == expected;
           });
}

} // namespace mad::sim
