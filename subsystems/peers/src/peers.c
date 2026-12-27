#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "peers/peers.h"

/** A bridge not heard for this long is treated as removed. */
static constexpr uint64_t PEER_TIMEOUT = 3 * MAD_SECOND;

/**
 *
 */
mad_peer *mad_peers_find(mad_peers *peers, mad_bridge_id id) {
    for (size_t i = 0; i < peers->count; ++i) {
        if (mad_same_bridge(peers->list[i].id, id)) {
            return &peers->list[i];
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
 * @param held The state that the bridge holds.
 * @param sender What the peer says about itself.
 * @param coordinates Whether the peer acts as coordinator.
 * @return How important it is.
 */
static peer_rank rank_of(const mad_state *held, const mad_sender *sender,
                         bool coordinates) {
    if (coordinates) {
        return RANK_COORDINATOR;
    }
    if (mad_state_find_card(held, sender->id) != nullptr) {
        return RANK_LISTED;
    }
    return sender->has_card ? RANK_CARD : RANK_NO_CARD;
}

/**
 * Finds the peer that has been gone for longest.
 *
 * @param peers The peers.
 * @return The peer, or nullptr if they are all present.
 */
static mad_peer *find_longest_gone(mad_peers *peers) {
    mad_peer *longest_gone = nullptr;
    for (size_t i = 0; i < peers->count; ++i) {
        mad_peer *peer = &peers->list[i];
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
 * @param peers The peers.
 * @param held The state that the bridge holds.
 * @param limit How important the one that needs its place is.
 * @return The peer, or nullptr if none is less important than that.
 */
static mad_peer *find_less_important(mad_peers *peers, const mad_state *held,
                                     peer_rank limit) {
    mad_peer *least = nullptr;
    for (size_t i = 0; i < peers->count; ++i) {
        mad_peer *peer = &peers->list[i];
        const bool coordinates =
            mad_same_bridge(peer->message.follows, peer->id);
        const peer_rank rank =
            rank_of(held, &peer->message.sender, coordinates);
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
mad_peer *mad_peers_find_or_add(mad_peers *peers, const mad_state *held,
                                const mad_sender *sender, bool coordinates) {
    const mad_bridge_id id = sender->id;
    mad_peer *peer = mad_peers_find(peers, id);
    if (peer != nullptr) {
        return peer;
    }
    if (peers->count < MAD_PEERS_MAX) {
        peer = &peers->list[peers->count++];
    } else {
        peer = find_longest_gone(peers);
    }
    if (peer == nullptr) {
        peer = find_less_important(peers, held,
                                   rank_of(held, sender, coordinates));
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
bool mad_peer_hear(mad_peer *peer, mad_instant now) {
    const bool was_gone = !peer->present;
    peer->present = true;
    peer->last_heard = now;
    return was_gone;
}

/**
 *
 */
void mad_peers_lose_link(mad_peers *peers) {
    const mad_bridge_id none = {};
    for (size_t i = 0; i < peers->count; ++i) {
        peers->list[i].message.follows = none;
    }
}

/**
 * @internal
 * A peer that is heard again may not say at once which coordinator it
 * follows, because any frame counts. It must not be taken for a follower of
 * the one it followed before.
 */
void mad_peers_poll(mad_peers *peers, mad_instant now) {
    const mad_bridge_id none = {};
    for (size_t i = 0; i < peers->count; ++i) {
        mad_peer *peer = &peers->list[i];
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
mad_instant mad_peers_next_poll(const mad_peers *peers) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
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
bool mad_peer_is_elsewhere(const mad_peer *peer, mad_bridge_id own) {
    const mad_bridge_id follows = peer->message.follows;
    return !mad_bridge_id_is_none(follows) && !mad_same_bridge(follows, own);
}

/**
 *
 */
const mad_peer *mad_peers_get(const mad_peers *peers, mad_bridge_id id) {
    for (size_t i = 0; i < peers->count; ++i) {
        if (mad_same_bridge(peers->list[i].id, id)) {
            return &peers->list[i];
        }
    }
    return nullptr;
}

/**
 *
 */
mad_state_kind mad_sender_kind(const mad_sender *sender) {
    if (sender->state_is_new) {
        return MAD_KIND_NEW;
    }
    return sender->state_is_chosen ? MAD_KIND_CHOSEN : MAD_KIND_UNTOUCHED;
}

/**
 *
 */
bool mad_message_is_listed_too_small(const mad_state_card *entry,
                                     const mad_bridge_message *message) {
    const unsigned fault = 1U << (unsigned)MAD_FAULT_VERSION;
    return (entry->faults & fault) != 0 && (message->faults & fault) == 0;
}

/**
 * How many bridges can be heard, including the one that is listening.
 *
 * @param peers The peers of the bridge that is listening.
 * @return The number of bridges.
 */
static size_t count_bridges(const mad_peers *peers) {
    size_t count = 1;
    for (size_t i = 0; i < peers->count; ++i) {
        count += mad_peer_counts(&peers->list[i]) ? 1 : 0;
    }
    return count;
}

/**
 * @internal
 * If the state fits, what the coordinator has said about the bridge only
 * holds for as long as there are too many bridges. Otherwise, bridges that
 * are left behind on their own might never have a coordinator again.
 */
bool mad_message_is_too_small(const mad_peers *peers, const mad_state *held,
                              const mad_bridge_message *message) {
    const uint8_t capacity = message->abilities.capacity;
    if (!mad_capacity_allows(capacity, 0, held->card_count,
                             held->route_count)) {
        return true;
    }
    const mad_state_card *entry = mad_state_find_card(held, message->sender.id);
    return entry != nullptr &&
           mad_message_is_listed_too_small(entry, message) &&
           !mad_capacity_allows(capacity, count_bridges(peers), 0, 0);
}

/**
 *
 */
bool mad_peer_is_too_small(const mad_peers *peers, const mad_state *held,
                           const mad_peer *peer) {
    return peer->described &&
           mad_message_is_too_small(peers, held, &peer->message);
}
