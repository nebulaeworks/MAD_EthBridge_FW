/**
 * @file election.h
 * @brief Which bridge coordinates, when another takes over, and when to give
 * way to bridges of another version.
 */

#pragma once

#include <stdint.h>

#include "base/types.h"
#include "peers/peers.h"
#include "state/state.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a bridge remembers about the election of a coordinator.
 */
typedef struct mad_election {
    /** The coordinator it follows, which can be itself, or none. */
    mad_bridge_id follows;

    /** When it began to follow that one, if it is another bridge. */
    mad_instant follows_since;

    /** When the first bridge's turn to take over begins. Until then, all of
     * them listen for a coordinator. */
    mad_instant turns_from;

    /** The coordinator it lost, or none. */
    mad_bridge_id lost;

    /** When it lost that one. */
    mad_instant lost_at;

    /** Whether it has heard any bridge since then. */
    bool heard_since_loss;

    /** Whether it is cut off from the rest of the system. */
    bool cut_off;

    /** Whether bridges of another version run the system. */
    bool yields;
} mad_election;

/**
 * What the election has to know about the bridge each time it is asked. The
 * bridge puts this together.
 */
typedef struct mad_election_view {
    /** The peers. */
    const mad_peers *peers;

    /** The state that the bridge holds. */
    const mad_state *held;

    /** What the bridge says about itself, including its own ID. */
    mad_sender sender;

    /** Whether it acts as coordinator. */
    bool is_coordinator;

    /** Whether the bridge would be too small for the system, if it followed
     * no coordinator. */
    bool is_too_small;
} mad_election_view;

/**
 * What the bridge has to do because of what the election decided. The election
 * has already changed its own fields.
 */
typedef struct mad_election_effects {
    /** The bridge has to stop coordinating. */
    bool stops_coordinator;

    /** The bridge has to give up any request for a state. */
    bool cancels_request;

    /** The bridge has begun to follow a coordinator. */
    bool began_following;

    /** The bridge has to begin to coordinate. */
    bool begins_coordinating;
} mad_election_effects;

/**
 * Starts listening for a coordinator.
 *
 * @param election The election.
 * @param now The current time.
 */
void mad_election_start(mad_election *election, mad_instant now);

/**
 * Notes that a peer that counts has been heard, which may mean that the
 * bridge is no longer cut off.
 *
 * @param election The election.
 * @param now The current time.
 */
void mad_election_hear(mad_election *election, mad_instant now);

/**
 * Follows another coordinator, or stops following, as needed.
 *
 * @param election The election.
 * @param view What it has to know about the bridge.
 * @param now The current time.
 * @return What the bridge has to do.
 */
[[nodiscard]] mad_election_effects
mad_election_poll(mad_election *election, const mad_election_view *view,
                  mad_instant now);

/**
 * When mad_election_poll() next has something to do.
 *
 * @param election The election.
 * @param view What it has to know about the bridge.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_election_next_poll(const mad_election *election,
                                                 const mad_election_view *view);

/**
 * Follows a coordinator.
 *
 * @param election The election.
 * @param now The current time.
 * @param id The coordinator.
 */
void mad_election_follow(mad_election *election, mad_instant now,
                         mad_bridge_id id);

/**
 * Notes that the bridge is its own coordinator.
 *
 * @param election The election.
 * @param own The bridge's own ID.
 */
void mad_election_coordinate(mad_election *election, mad_bridge_id own);

/**
 * Notes that the bridge follows no coordinator.
 *
 * @param election The election.
 */
void mad_election_stop(mad_election *election);

/**
 * Which of two coordinators that meet is to stay.
 *
 * @param a What the first one last announced.
 * @param b What the second one last announced.
 * @return Whether the first one stays.
 */
[[nodiscard]] bool mad_election_stays(const mad_coordinator_message *a,
                                      const mad_coordinator_message *b);

/**
 * The coordinator that a bridge follows.
 *
 * @param election The election.
 * @return Its ID, which is the bridge's own if it coordinates, or none.
 */
[[nodiscard]] mad_bridge_id mad_election_follows(const mad_election *election);

/**
 * Since when a bridge follows its coordinator.
 *
 * @param election The election.
 * @return That time.
 */
[[nodiscard]] mad_instant mad_election_since(const mad_election *election);

/**
 * Whether a bridge has had no contact with any other for a while.
 *
 * @param election The election.
 * @return Whether it is cut off.
 */
[[nodiscard]] bool mad_election_is_cut_off(const mad_election *election);

/**
 * Whether a bridge stays out of the system, because bridges of another version
 * run it.
 *
 * @param election The election.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_election_yields(const mad_election *election);

#ifdef __cplusplus
}
#endif
