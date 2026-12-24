#include <string.h>

#include "internal.h"
#include "time_units.h"

/** A bridge not heard for this long is treated as removed. */
static constexpr uint64_t PEER_TIMEOUT = 3 * MAD_SECOND;

/**
 *
 */
mad_peer *mad_peers_find(mad_bridge *bridge, mad_bridge_id id) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        if (mad_same_bridge(bridge->peers[i].id, id)) {
            return &bridge->peers[i];
        }
    }
    return nullptr;
}

/**
 * Finds room for another peer. Once the list is full, that is the place of
 * the one that has been gone for longest.
 *
 * @param bridge The bridge.
 * @return The place, or nullptr if every peer in a full list is present.
 */
static mad_peer *find_room(mad_bridge *bridge) {
    if (bridge->peer_count < MAD_PEERS_MAX) {
        return &bridge->peers[bridge->peer_count++];
    }
    mad_peer *longest_gone = nullptr;
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        if (!peer->present &&
            (longest_gone == nullptr ||
             mad_instant_reached(peer->last_heard, longest_gone->last_heard))) {
            longest_gone = peer;
        }
    }
    return longest_gone;
}

/**
 *
 */
mad_peer *mad_peers_find_or_add(mad_bridge *bridge, mad_bridge_id id) {
    mad_peer *peer = mad_peers_find(bridge, id);
    if (peer != nullptr) {
        return peer;
    }
    peer = find_room(bridge);
    if (peer == nullptr) {
        return nullptr;
    }
    memset(peer, 0, sizeof *peer);
    peer->id = id;
    peer->announced_at.ns = MAD_NEVER;
    return peer;
}

/**
 *
 */
void mad_peers_hear(mad_bridge *bridge, mad_instant now, mad_peer *peer) {
    if (!peer->present) {
        bridge->coordination.last_arrival = now;
    }
    peer->present = true;
    peer->last_heard = now;
    mad_clock_hear(&bridge->clock, now, peer->message.synchronised);
}

/**
 *
 */
void mad_peers_poll(mad_bridge *bridge, mad_instant now) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        if (mad_instant_reached(
                mad_instant_after(peer->last_heard, PEER_TIMEOUT), now)) {
            peer->present = false;
        }
    }
}

/**
 *
 */
mad_instant mad_peers_next_poll(const mad_bridge *bridge) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        if (peer->present) {
            next = mad_instant_earlier(
                next, mad_instant_after(peer->last_heard, PEER_TIMEOUT));
        }
    }
    return next;
}

/**
 *
 */
bool mad_peer_counts(const mad_peer *peer) {
    return peer->present && peer->version == MAD_PROTOCOL_VERSION;
}

/**
 *
 */
const mad_peer *mad_bridge_find_peer(const mad_bridge *bridge,
                                     mad_bridge_id id) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        if (mad_same_bridge(bridge->peers[i].id, id)) {
            return &bridge->peers[i];
        }
    }
    return nullptr;
}
