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

    /** When it was last heard after it had been gone, or for the first time.
     * What others keep about it from before is not about this stay. */
    mad_instant present_since;
} mad_peer;

/**
 * What a bridge needs to know to take a message of a peer.
 */
typedef struct mad_peers_world {
    /** The state that the bridge holds, in which cards are listed. */
    const mad_state *held;

    /** The current time. */
    mad_instant now;
} mad_peers_world;

/**
 * Which version of the protocol a peer is asked to speak.
 */
typedef enum mad_peer_version : uint8_t {
    /** The version of this library. */
    MAD_PEER_SAME_VERSION,

    /** Any other version. */
    MAD_PEER_OTHER_VERSION
} mad_peer_version;

/**
 * The other bridges that a bridge has heard.
 */
typedef struct mad_peers {
    /** How many entries of the list are in use. */
    size_t count;

    /** The highest generation number that a peer has said it holds, or 0 if
     * none has. */
    uint32_t highest_generation;

    /** When a peer last appeared that was not there before. */
    mad_instant last_arrival;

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
[[nodiscard]] const mad_peer *mad_peers_get(const mad_peers *peers,
                                            mad_bridge_id id);

/**
 * Takes a BRIDGE or COORDINATOR message of a peer into its entry, and makes
 * the entry if there is none. Once the list is full, the entry of one that has
 * gone is taken over, or else that of one that is less important. If the
 * peer holds a state of a higher generation than any heard before, that is
 * kept in the highest generation.
 *
 * @param peers The peers.
 * @param world What the bridge knows.
 * @param source The MAC address the message came from.
 * @param header Its control header.
 * @param body What follows the header.
 * @return The peer, or nullptr if the message cannot be read, is not from
 *         the one it came from, or there is no room.
 */
[[nodiscard]] const mad_peer *
mad_peers_take_message(mad_peers *peers, const mad_peers_world *world,
                       mad_bridge_id source, const mad_control_header *header,
                       const uint8_t *body);

/**
 * Notes that a peer has just been heard. If it had been gone until now, that
 * is the last arrival.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 * @param now The current time.
 */
void mad_peers_hear(mad_peers *peers, mad_bridge_id id, mad_instant now);

/**
 * Forgets which state a peer holds, so that it is passed over until its next
 * BRIDGE message.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 */
void mad_peers_forget_held(mad_peers *peers, mad_bridge_id id);

/**
 * Takes the settings that a peer's card has been written, which the peer says
 * itself a little later.
 *
 * @param peers The peers.
 * @param id The peer's bridge ID.
 * @param settings The settings that its card has now.
 */
void mad_peers_take_settings(mad_peers *peers, mad_bridge_id id,
                             const mad_card_settings *settings);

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
 * Whether a peer is there and speaks a certain version. With this library's
 * version, the rules for choosing a coordinator include it.
 *
 * @param peer The peer.
 * @param version Which version it is asked to speak.
 * @return Whether it is there and does.
 */
[[nodiscard]] bool mad_peer_is_present_with(const mad_peer *peer,
                                            mad_peer_version version);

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
