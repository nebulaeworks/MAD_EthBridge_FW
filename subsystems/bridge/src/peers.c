#include <string.h>

#include "base/time_units.h"
#include "internal.h"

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
 * How important it is to keep track of a peer.
 */
typedef enum peer_rank : uint8_t {
    /** It has no card. */
    RANK_NO_CARD,

    /** Its card may have to be reported as left out. */
    RANK_CARD,

    /** Its card is listed in the shared state. */
    RANK_LISTED,

    /** It acts as coordinator. */
    RANK_COORDINATOR
} peer_rank;

/**
 * Works out how important a peer is.
 *
 * @param bridge The bridge.
 * @param sender What the peer says about itself.
 * @param coordinates Whether the peer acts as coordinator.
 * @return How important it is.
 */
static peer_rank rank_of(const mad_bridge *bridge, const mad_sender *sender,
                         bool coordinates) {
    if (coordinates) {
        return RANK_COORDINATOR;
    }
    if (mad_state_find_card(mad_store_held(&bridge->store), sender->id) !=
        nullptr) {
        return RANK_LISTED;
    }
    return sender->has_card ? RANK_CARD : RANK_NO_CARD;
}

/**
 * Finds the peer that has been gone for longest.
 *
 * @param bridge The bridge.
 * @return The peer, or nullptr if they are all present.
 */
static mad_peer *find_longest_gone(mad_bridge *bridge) {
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
 * Finds the least important peer.
 *
 * @internal
 * One that is dropped never comes back in place of another, because all of
 * those that are left are at least as important.
 *
 * @param bridge The bridge.
 * @param limit How important the one that needs its place is.
 * @return The peer, or nullptr if none is less important than that.
 */
static mad_peer *find_less_important(mad_bridge *bridge, peer_rank limit) {
    mad_peer *least = nullptr;
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        const bool coordinates =
            mad_same_bridge(peer->message.follows, peer->id);
        const peer_rank rank =
            rank_of(bridge, &peer->message.sender, coordinates);
        if (rank < limit) {
            least = peer;
            limit = rank;
        }
    }
    return least;
}

/**
 *
 */
mad_peer *mad_peers_find_or_add(mad_bridge *bridge, const mad_sender *sender,
                                bool coordinates) {
    const mad_bridge_id id = sender->id;
    mad_peer *peer = mad_peers_find(bridge, id);
    if (peer != nullptr) {
        return peer;
    }
    if (bridge->peer_count < MAD_PEERS_MAX) {
        peer = &bridge->peers[bridge->peer_count++];
    } else {
        peer = find_longest_gone(bridge);
    }
    if (peer == nullptr) {
        peer =
            find_less_important(bridge, rank_of(bridge, sender, coordinates));
    }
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
void mad_peers_lose_link(mad_bridge *bridge) {
    const mad_bridge_id none = {};
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        bridge->peers[i].message.follows = none;
    }
}

/**
 * @internal
 * A peer that is heard again may not say at once which coordinator it
 * follows, because any frame counts. It must not be taken for a follower of
 * the one it followed before.
 */
void mad_peers_poll(mad_bridge *bridge, mad_instant now) {
    const mad_bridge_id none = {};
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        if (mad_instant_reached(
                mad_instant_after(peer->last_heard, PEER_TIMEOUT), now)) {
            peer->present = false;
            peer->is_compared = false;
            peer->message.follows = none;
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
bool mad_peer_is_foreign(const mad_peer *peer) {
    return peer->present && peer->version != MAD_PROTOCOL_VERSION;
}

/**
 * @internal
 * When two systems meet, the coordinator that is about to stop must not add
 * the other one's cards to its state. If that is chosen, it would then seem
 * to suit the other system.
 */
bool mad_peer_is_elsewhere(const mad_bridge *bridge, const mad_peer *peer) {
    const mad_bridge_id follows = peer->message.follows;
    return !mad_bridge_id_is_none(follows) &&
           !mad_same_bridge(follows, bridge->config.id);
}

/**
 *
 */
bool mad_bridge_hears(const mad_bridge *bridge, mad_bridge_id id) {
    const mad_peer *peer = mad_bridge_find_peer(bridge, id);
    return peer != nullptr && peer->present;
}

/**
 *
 */
const mad_bridge_message *mad_bridge_heard_from(const mad_bridge *bridge,
                                                mad_bridge_id id) {
    const mad_peer *peer = mad_bridge_find_peer(bridge, id);
    return peer != nullptr ? &peer->message : nullptr;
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
