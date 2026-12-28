#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "peers/peers.h"

/** A bridge not heard for this long is treated as removed. */
static constexpr uint64_t PEER_TIMEOUT = 3 * MAD_SECOND;

/**
 * Finds a peer that has been heard before.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 * @return The peer, or nullptr.
 */
static mad_peer *find(mad_peers *peers, mad_bridge_id id) {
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
 * Finds a peer, or makes room for a new one. Once the list is full, it takes
 * the place of one that has gone, or else of one that is less important.
 *
 * @param peers The peers.
 * @param held The state that the bridge holds, in which cards are listed.
 * @param sender What the peer says about itself.
 * @param coordinates Whether the peer acts as coordinator.
 * @return The peer, or nullptr if there is no room.
 */
static mad_peer *find_or_add(mad_peers *peers, const mad_state *held,
                             const mad_sender *sender, bool coordinates) {
    const mad_bridge_id id = sender->id;
    mad_peer *peer = find(peers, id);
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
 * Takes a BRIDGE message.
 *
 * @param peers The peers.
 * @param world What the bridge knows.
 * @param source The MAC address the message came from.
 * @param header Its control header.
 * @param body What follows the header.
 * @return The peer, or nullptr.
 */
static const mad_peer *take_bridge(mad_peers *peers,
                                   const mad_peers_world *world,
                                   mad_bridge_id source,
                                   const mad_control_header *header,
                                   const uint8_t *body) {
    mad_bridge_message message = {};
    const bool own_version = header->version == MAD_PROTOCOL_VERSION;
    const bool readable =
        own_version ? mad_read_bridge_message(body, header->length, &message)
                    : mad_read_sender(body, header->length, &message.sender);
    if (!readable || !mad_same_bridge(message.sender.id, source)) {
        return nullptr;
    }
    mad_peer *peer = find_or_add(peers, world->held, &message.sender,
                                 mad_same_bridge(message.follows, source));
    if (peer == nullptr) {
        return nullptr;
    }
    peer->version = header->version;
    peer->described = own_version;
    peer->message = message;
    return peer;
}

/**
 * Takes a COORDINATOR message.
 *
 * @internal
 * It is newer than the sender's last BRIDGE message, so what the two have
 * in common is updated there as well.
 *
 * @param peers The peers.
 * @param world What the bridge knows.
 * @param source The MAC address the message came from.
 * @param header Its control header.
 * @param body What follows the header.
 * @return The peer, or nullptr.
 */
static const mad_peer *take_coordinator(mad_peers *peers,
                                        const mad_peers_world *world,
                                        mad_bridge_id source,
                                        const mad_control_header *header,
                                        const uint8_t *body) {
    mad_coordinator_message message = {};
    if (header->version != MAD_PROTOCOL_VERSION ||
        !mad_read_coordinator_message(body, header->length, &message) ||
        !mad_same_bridge(message.sender.id, source)) {
        return nullptr;
    }
    mad_peer *peer = find_or_add(peers, world->held, &message.sender, true);
    if (peer == nullptr) {
        return nullptr;
    }
    peer->version = header->version;
    peer->announced_at = world->now;
    peer->announcement = message;
    peer->message.sender = message.sender;
    peer->message.held = message.held;
    peer->message.follows = source;
    return peer;
}

/**
 *
 */
const mad_peer *mad_peers_take_message(mad_peers *peers,
                                       const mad_peers_world *world,
                                       mad_bridge_id source,
                                       const mad_control_header *header,
                                       const uint8_t *body) {
    const mad_peer *peer =
        header->message == MAD_MESSAGE_COORDINATOR
            ? take_coordinator(peers, world, source, header, body)
            : take_bridge(peers, world, source, header, body);
    if (peer != nullptr && mad_generation_higher(peer->message.held.generation,
                                                 peers->highest_generation)) {
        peers->highest_generation = peer->message.held.generation;
    }
    return peer;
}

/**
 * @internal
 * A peer without an entry is not noted, because nothing is known about it.
 */
void mad_peers_hear(mad_peers *peers, mad_bridge_id id, mad_instant now) {
    mad_peer *peer = find(peers, id);
    if (peer == nullptr) {
        return;
    }
    if (!peer->present) {
        peer->present_since = now;
        peers->last_arrival = now;
    }
    peer->present = true;
    peer->last_heard = now;
}

/**
 *
 */
void mad_peers_forget_held(mad_peers *peers, mad_bridge_id id) {
    mad_peer *peer = find(peers, id);
    if (peer != nullptr) {
        memset(&peer->message.held, 0, sizeof peer->message.held);
    }
}

/**
 *
 */
void mad_peers_take_settings(mad_peers *peers, mad_bridge_id id,
                             const mad_card_settings *settings) {
    mad_peer *peer = find(peers, id);
    if (peer != nullptr) {
        peer->message.settings = *settings;
    }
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
bool mad_peer_is_present_with(const mad_peer *peer, mad_peer_version version) {
    const bool same = peer->version == MAD_PROTOCOL_VERSION;
    return peer->present && same == (version == MAD_PEER_SAME_VERSION);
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
        count +=
            mad_peer_is_present_with(&peers->list[i], MAD_PEER_SAME_VERSION)
                ? 1
                : 0;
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
