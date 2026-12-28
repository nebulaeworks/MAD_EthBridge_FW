#include "internal.h"

/**
 * Whether a bridge is too small for the system that it has joined.
 *
 * @param bridge The bridge.
 * @param has_coordinator Whether it follows a coordinator.
 * @return Whether it is.
 */
static bool is_too_small_with(const mad_bridge *bridge, bool has_coordinator) {
    if (mad_bridge_is_coordinator(bridge)) {
        return false;
    }
    const mad_state_version unfit =
        mad_sync_get_status(&bridge->coordination.sync, &bridge->store).unfit;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (!mad_state_version_is_none(unfit) &&
            mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            !mad_state_version_newer(unfit, peer->message.held)) {
            return true;
        }
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(&bridge->store), own.sender.id);
    if (has_coordinator && entry != nullptr &&
        mad_message_is_listed_too_small(entry, &own)) {
        return true;
    }
    return mad_message_is_too_small(&bridge->peers,
                                    mad_store_held(&bridge->store), &own);
}

/**
 * @internal
 * A state that was too large only matters while there is a bridge that holds
 * it, or one that came after it. While there is a coordinator, what it says
 * counts, because it knows of more bridges, such as those of absent cards.
 */
bool mad_bridge_is_too_small(const mad_bridge *bridge) {
    return is_too_small_with(
        bridge, !mad_bridge_id_is_none(
                    mad_follower_follows(&bridge->coordination.follower)));
}

/**
 *
 */
bool mad_bridge_is_too_small_alone(const mad_bridge *bridge) {
    return is_too_small_with(bridge, false);
}
