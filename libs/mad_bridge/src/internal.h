/**
 * @file
 * How the parts of a bridge call each other. Each part has its own file, and
 * only calls those further down this list:
 *
 * - bridge.c takes what happens and hands it to the others.
 * - follower.c decides which coordinator to follow, and when to take over.
 * - coordinator.c does the coordinator's work: the shared state and its
 *   announcements.
 * - exchange.c moves the shared state between bridges.
 * - choice.c decides which state a coordinator takes over from another bridge.
 * - capacity.c decides whether bridges are large enough for the system.
 * - peers.c knows which other bridges are there.
 * - self.c says what the bridge itself is and does.
 *
 * What a part further up has to know is returned to bridge.c, which passes
 * it on.
 */

#pragma once

#include "mad_bridge/bridge.h"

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

/** @name self.c
 * @{ */

/**
 * Builds a bridge's BRIDGE message.
 *
 * @param bridge The bridge.
 * @return The message, as things stand.
 */
[[nodiscard]] mad_bridge_message mad_bridge_describe(const mad_bridge *bridge);

/**
 * Picks a random time for a message that an event has caused.
 *
 * @param bridge The bridge.
 * @param now When the event happened.
 * @return When to send the message.
 */
[[nodiscard]] mad_instant mad_bridge_soon(mad_bridge *bridge, mad_instant now);

/** @}
 * @name peers.c
 * @{ */

/**
 * Finds a peer that has been heard before.
 *
 * @param bridge The bridge.
 * @param id The peer's bridge ID.
 * @return The peer, or nullptr.
 */
[[nodiscard]] mad_peer *mad_peers_find(mad_bridge *bridge, mad_bridge_id id);

/**
 * Finds a peer, or makes room for a new one. Once the list is full, it takes
 * the place of one that has gone, or else of one that is less important.
 *
 * @param bridge The bridge.
 * @param sender What the peer says about itself.
 * @param coordinates Whether the peer acts as coordinator.
 * @return The peer, or nullptr if there is no room.
 */
[[nodiscard]] mad_peer *mad_peers_find_or_add(mad_bridge *bridge,
                                              const mad_sender *sender,
                                              bool coordinates);

/**
 * Notes that a peer has just been heard. If it counts, mad_follower_hear()
 * has to be told as well.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param peer The peer.
 */
void mad_peers_hear(mad_bridge *bridge, mad_instant now, mad_peer *peer);

/**
 * Forgets which coordinators the peers follow, because that may change while
 * the link is down.
 *
 * @param bridge The bridge.
 */
void mad_peers_lose_link(mad_bridge *bridge);

/**
 * Notices peers that have not been heard for too long.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_peers_poll(mad_bridge *bridge, mad_instant now);

/**
 * When mad_peers_poll() next has something to do.
 *
 * @param bridge The bridge.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_peers_next_poll(const mad_bridge *bridge);

/**
 * Whether a peer is there and speaks this library's version, so that the
 * rules for choosing a coordinator include it.
 *
 * @param peer The peer.
 * @return Whether it counts.
 */
[[nodiscard]] bool mad_peer_counts(const mad_peer *peer);

/** @}
 * @name capacity.c
 * @{ */

/**
 * Whether a peer is too small for the system that this bridge is part of.
 * mad_bridge_is_too_small() says the same about the bridge itself.
 *
 * @param bridge The bridge.
 * @param peer The peer.
 * @return Whether it is, as far as this bridge can tell.
 */
[[nodiscard]] bool mad_peer_is_too_small(const mad_bridge *bridge,
                                         const mad_peer *peer);

/**
 * Whether enough is known about a card to list it: what it is, or that it
 * has a fault.
 *
 * @param message What its bridge says.
 * @return Whether there is.
 */
[[nodiscard]] bool mad_card_is_known(const mad_bridge_message *message);

/**
 * Decides which bridges and cards are part of the system, so that it never
 * outgrows the smallest CAPACITY in it.
 *
 * @param bridge The coordinator, whose peers and own card are given places.
 * @param state The state that is about to be changed.
 */
void mad_capacity_assign_places(mad_bridge *bridge, const mad_state *state);

/** @}
 * @name choice.c
 * @{ */

/**
 * Finds a peer whose state the coordinator has to fetch, because it may have
 * to replace its own.
 *
 * @param bridge The coordinator.
 * @return The peer, or nullptr if there is none.
 */
[[nodiscard]] const mad_peer *mad_choice_find_state(const mad_bridge *bridge);

/**
 * Whether the state that has just arrived is to replace the coordinator's
 * own. A chosen state wins over one that is not, but only if it lists every
 * card that is there.
 *
 * @param bridge The coordinator, which has every part of the state.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_choice_takes_over(const mad_bridge *bridge);

/** @}
 * @name follower.c
 * @{ */

/**
 * Starts listening for a coordinator.
 *
 * @param bridge The bridge, which has just started.
 * @param now The current time.
 */
void mad_follower_start(mad_bridge *bridge, mad_instant now);

/**
 * Notes that a peer that counts has been heard, which may mean that the
 * bridge is no longer cut off.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_follower_hear(mad_bridge *bridge, mad_instant now);

/**
 * Takes a peer's announcement that it is coordinator, once it has been
 * stored in the peer.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param peer The peer.
 */
void mad_follower_take_announcement(mad_bridge *bridge, mad_instant now,
                                    const mad_peer *peer);

/**
 * Follows, leaves or replaces a coordinator if it is time to.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_follower_poll(mad_bridge *bridge, mad_instant now);

/**
 * When mad_follower_poll() next has something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_follower_next_poll(const mad_bridge *bridge);

/** @}
 * @name coordinator.c
 * @{ */

/**
 * Makes a bridge the coordinator.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_begin(mad_bridge *bridge, mad_instant now);

/**
 * Stops being the coordinator.
 *
 * @param bridge The bridge.
 */
void mad_coordinator_stop(mad_bridge *bridge);

/**
 * Starts or stops a coordinator's messages as its link comes and goes.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_change_link(mad_bridge *bridge, mad_instant now);

/**
 * Builds a coordinator's announcement.
 *
 * @param bridge The bridge.
 * @return The announcement, as things stand.
 */
[[nodiscard]] mad_coordinator_message
mad_coordinator_describe(const mad_bridge *bridge);

/**
 * Takes the outcome of asking a peer for its state.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param target The peer that was asked.
 * @param received Whether its state is now held.
 */
void mad_coordinator_adopted(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id target, bool received);

/**
 * Publishes a new shared state if anything in it has to change.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_poll(mad_bridge *bridge, mad_instant now);

/**
 * Finds the next message that only the coordinator sends.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_coordinator_send(mad_bridge *bridge, mad_instant now,
                                        mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_coordinator_next_poll(const mad_bridge *bridge);

/** @}
 * @name exchange.c
 * @{ */

/**
 * How asking a peer for its shared state went. If this bridge is the
 * coordinator, mad_coordinator_adopted() has to be told once it has ended.
 */
typedef enum mad_exchange_outcome {
    /** It has not ended just now, or nothing had been asked for. */
    MAD_EXCHANGE_NOT_ENDED,

    /** The state is now held. */
    MAD_EXCHANGE_RECEIVED,

    /** The state did not arrive, or was of no use. */
    MAD_EXCHANGE_FAILED,

    /** The state is too large for this bridge, which must not coordinate the
     * system that it belongs to. */
    MAD_EXCHANGE_TOO_LARGE,
} mad_exchange_outcome;

/**
 * Asks a peer for its shared state.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param target The peer.
 */
void mad_exchange_ask(mad_bridge *bridge, mad_instant now,
                      mad_bridge_id target);

/**
 * Forgets the state that has been asked for, but not what other bridges
 * have asked for.
 *
 * @param bridge The bridge.
 */
void mad_exchange_cancel(mad_bridge *bridge);

/**
 * Forgets every request, in both directions, because the link is down.
 *
 * @param bridge The bridge.
 */
void mad_exchange_lose_link(mad_bridge *bridge);

/**
 * Takes a GET_STATE request.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who asks.
 * @param request_id Their REQUEST_ID.
 */
void mad_exchange_take_request(mad_bridge *bridge, mad_instant now,
                               mad_bridge_id source, uint16_t request_id);

/**
 * Takes a GET_STATE reply.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who replies.
 * @param header Its control header.
 * @param body What follows the header.
 * @return Whether that ended this bridge's own request, and how.
 */
[[nodiscard]] mad_exchange_outcome
mad_exchange_take_reply(mad_bridge *bridge, mad_instant now,
                        mad_bridge_id source, const mad_control_header *header,
                        const uint8_t *body);

/**
 * Takes a STATE message.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param body What follows the header.
 */
void mad_exchange_take_state(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/**
 * Notices missed states and requests that have had no reply.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether that ended this bridge's own request, and how.
 */
[[nodiscard]] mad_exchange_outcome mad_exchange_poll(mad_bridge *bridge,
                                                     mad_instant now);

/**
 * Finds the next request or reply to send.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_exchange_send(mad_bridge *bridge, mad_instant now,
                                     mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_exchange_next_poll(const mad_bridge *bridge);

/** @} */
