/**
 * @file peers.h
 * @brief What a bridge knows about the other bridges it hears.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "state/state.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Other bridges that one bridge can keep track of. Any more are ignored
 * until one of them has gone. With the bridge itself, that is one more than
 * it can work with, so that it can tell when there are too many. */
constexpr size_t MAD_PEERS_MAX = MAD_BRIDGES_PER_STEP * MAD_CAPACITY;

/**
 * What the coordinator has decided about a bridge and its card.
 */
typedef enum mad_place : uint8_t {
    /** Nothing yet, because too little is known about it. */
    MAD_PLACE_UNDECIDED,

    /** It is part of the system. */
    MAD_PLACE_IN,

    /** The system is too large for it, or it speaks another version. Its card
     * is listed with a fault. */
    MAD_PLACE_TOO_SMALL,

    /** There is no room for it. Its card is not listed. */
    MAD_PLACE_LEFT_OUT
} mad_place;

/**
 * The interrupts of a bridge's own card, on their way to one other controller.
 */
typedef struct mad_event_delivery {
    /** What to send next. Its flags are 0 if there is nothing. */
    mad_card_event waiting;

    /** Whether an EVENT message has been sent, or is about to be, that has not
     * been replied to. */
    bool is_active;

    /** What that one says. */
    mad_card_event event;

    /** Its REQUEST_ID, which stays the same if it is repeated. */
    uint16_t id;

    /** How many times it has been sent. */
    uint8_t sent;

    /** When to send it again, or give up. */
    mad_instant due;
} mad_event_delivery;

/**
 * What a bridge knows about another one.
 */
typedef struct mad_peer {
    /** The other bridge. */
    mad_bridge_id id;

    /** Whether it has been heard recently enough to count as there. */
    bool present;

    /** When it was last heard. */
    mad_instant last_heard;

    /** The protocol version it speaks. */
    uint8_t version;

    /** Whether it has sent a BRIDGE message that could be read in full. */
    bool described;

    /** Its last BRIDGE message. If it speaks another version, only the
     * sender is known. */
    mad_bridge_message message;

    /** When it last announced itself as coordinator, or MAD_NEVER. */
    mad_instant announced_at;

    /** Its last announcement as coordinator. */
    mad_coordinator_message announcement;

    /** What this bridge has decided about it, if it is the coordinator. */
    mad_place place;

    /** Whether this bridge, as coordinator, has added its card to the state
     * and has not looked at it since. */
    bool is_newcomer;

    /** Whether this bridge, as coordinator, has worked out which settings to
     * give back to its card, since it came from a state of a lesser kind. What
     * it says after that is not from before. */
    bool is_compared;

    /** When this bridge, as coordinator, may next write to its card. */
    mad_instant write_from;

    /** What its controller is being told about this bridge's card. */
    mad_event_delivery delivery;
} mad_peer;

/**
 * The other bridges that a bridge has heard.
 */
typedef struct mad_peers {
    /** How many entries of the list are in use. */
    size_t count;

    /** The peers, in the order that they were first heard. */
    mad_peer list[MAD_PEERS_MAX];
} mad_peers;

/**
 * How much a state is worth keeping, the least first.
 */
typedef enum mad_state_kind : uint8_t {
    /** It is new, or there is none. */
    MAD_KIND_NEW,

    /** It is established, but nobody has decided on it. */
    MAD_KIND_UNTOUCHED,

    /** It is chosen. */
    MAD_KIND_CHOSEN
} mad_state_kind;

/**
 * Whether two bridge IDs are the same.
 *
 * @param a The first ID.
 * @param b The second ID.
 * @return Whether they are equal.
 */
static inline bool mad_same_bridge(mad_bridge_id a, mad_bridge_id b) {
    return mad_bridge_id_compare(a, b) == 0;
}

/**
 * Finds a peer that has been heard before.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 * @return The peer, or nullptr.
 */
[[nodiscard]] mad_peer *mad_peers_find(mad_peers *peers, mad_bridge_id id);

/**
 * Finds a peer that has been heard before, without the right to change it.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 * @return The peer, or nullptr.
 */
[[nodiscard]] const mad_peer *mad_peers_get(const mad_peers *peers,
                                            mad_bridge_id id);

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
[[nodiscard]] mad_peer *mad_peers_find_or_add(mad_peers *peers,
                                              const mad_state *held,
                                              const mad_sender *sender,
                                              bool coordinates);

/**
 * Notes that a peer has just been heard.
 *
 * @param peer The peer.
 * @param now The current time.
 * @return Whether it had been gone until now.
 */
bool mad_peer_hear(mad_peer *peer, mad_instant now);

/**
 * Forgets which coordinators the peers follow, because that may change while
 * the link is down.
 *
 * @param peers The peers.
 */
void mad_peers_lose_link(mad_peers *peers);

/**
 * Notices peers that have not been heard for too long.
 *
 * @param peers The peers.
 * @param now The current time.
 */
void mad_peers_poll(mad_peers *peers, mad_instant now);

/**
 * When mad_peers_poll() next has something to do.
 *
 * @param peers The peers.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_peers_next_poll(const mad_peers *peers);

/**
 * Whether a peer is there and speaks this library's version, so that the
 * rules for choosing a coordinator include it.
 *
 * @param peer The peer.
 * @return Whether it counts.
 */
[[nodiscard]] bool mad_peer_counts(const mad_peer *peer);

/**
 * Whether a peer is there, but speaks another version.
 *
 * @param peer The peer.
 * @return Whether that is so.
 */
[[nodiscard]] bool mad_peer_is_foreign(const mad_peer *peer);

/**
 * Whether a peer follows a different coordinator, so that its card is part of
 * another system.
 *
 * @param peer The peer.
 * @param own The bridge that asks, which is the coordinator.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_peer_is_elsewhere(const mad_peer *peer,
                                         mad_bridge_id own);

/**
 * What kind of state a bridge holds.
 *
 * @param sender What the bridge says about itself.
 * @return The kind, if it holds one.
 */
[[nodiscard]] mad_state_kind mad_sender_kind(const mad_sender *sender);

/**
 * Whether the coordinator has listed a card with a fault because its bridge
 * is too small. The card's own bridge does not report that fault, unless the
 * card has it as well.
 *
 * @param entry The card's entry.
 * @param message What its bridge says.
 * @return Whether that is so.
 */
[[nodiscard]] bool
mad_message_is_listed_too_small(const mad_state_card *entry,
                                const mad_bridge_message *message);

/**
 * Whether a bridge is too small, going by the state that another one holds.
 *
 * @param peers The peers of the bridge that holds the state.
 * @param held The state that it holds.
 * @param message What the bridge in question says.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_message_is_too_small(const mad_peers *peers,
                                            const mad_state *held,
                                            const mad_bridge_message *message);

/**
 * Whether a peer is too small for the system that a bridge is part of.
 *
 * @param peers The peers of the bridge.
 * @param held The state that it holds.
 * @param peer The peer.
 * @return Whether it is, as far as that bridge can tell.
 */
[[nodiscard]] bool mad_peer_is_too_small(const mad_peers *peers,
                                         const mad_state *held,
                                         const mad_peer *peer);

#ifdef __cplusplus
}
#endif
