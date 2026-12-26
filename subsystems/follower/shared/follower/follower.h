/**
 * @file follower.h
 * @brief Which coordinator a bridge follows, and when it takes over.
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
 * What a bridge remembers about coordinators.
 */
typedef struct mad_follower {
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
} mad_follower;

/**
 * What a follower has to know about the bridge each time it is asked. The
 * bridge puts this together.
 */
typedef struct mad_follower_view {
    /** The peers. */
    const mad_peers *peers;

    /** The state that the bridge holds. */
    const mad_state *held;

    /** The bridge's own ID. */
    mad_bridge_id own;

    /** Whether it acts as coordinator. */
    bool is_coordinator;

    /** Whether bridges of another version run the system, so that this one
     * has to stay out of it. */
    bool has_to_yield;

    /** Whether the bridge would be too small for the system, if it followed
     * no coordinator. */
    bool is_too_small;
} mad_follower_view;

/**
 * What the bridge has to do because of what the follower decided. The follower
 * has already changed its own fields.
 */
typedef struct mad_follower_effects {
    /** The bridge has to stop coordinating. */
    bool stops_coordinator;

    /** The bridge has to give up any request for a state. */
    bool cancels_request;

    /** The bridge has begun to follow a coordinator. */
    bool began_following;

    /** The bridge has to begin to coordinate. */
    bool begins_coordinating;
} mad_follower_effects;

/**
 * Starts listening for a coordinator.
 *
 * @param follower The follower.
 * @param now The current time.
 */
void mad_follower_start(mad_follower *follower, mad_instant now);

/**
 * Notes that a peer that counts has been heard, which may mean that the
 * bridge is no longer cut off.
 *
 * @param follower The follower.
 * @param now The current time.
 */
void mad_follower_hear(mad_follower *follower, mad_instant now);

/**
 * Follows another coordinator, or stops following, as needed.
 *
 * @param follower The follower.
 * @param view What it has to know about the bridge.
 * @param now The current time.
 * @return What the bridge has to do.
 */
[[nodiscard]] mad_follower_effects
mad_follower_poll(mad_follower *follower, const mad_follower_view *view,
                  mad_instant now);

/**
 * When mad_follower_poll() next has something to do.
 *
 * @param follower The follower.
 * @param view What it has to know about the bridge.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_follower_next_poll(const mad_follower *follower,
                                                 const mad_follower_view *view);

/**
 * Follows a coordinator.
 *
 * @param follower The follower.
 * @param now The current time.
 * @param id The coordinator.
 */
void mad_follower_follow(mad_follower *follower, mad_instant now,
                         mad_bridge_id id);

/**
 * Notes that the bridge is its own coordinator.
 *
 * @param follower The follower.
 * @param own The bridge's own ID.
 */
void mad_follower_coordinate(mad_follower *follower, mad_bridge_id own);

/**
 * Notes that the bridge follows no coordinator.
 *
 * @param follower The follower.
 */
void mad_follower_stop(mad_follower *follower);

/**
 * Which of two coordinators that meet is to stay.
 *
 * @param a What the first one last announced.
 * @param b What the second one last announced.
 * @return Whether the first one stays.
 */
[[nodiscard]] bool mad_follower_stays(const mad_coordinator_message *a,
                                      const mad_coordinator_message *b);

/**
 * The coordinator that a bridge follows.
 *
 * @param follower The follower.
 * @return Its ID, which is the bridge's own if it coordinates, or none.
 */
[[nodiscard]] mad_bridge_id mad_follower_follows(const mad_follower *follower);

/**
 * Since when a bridge follows its coordinator.
 *
 * @param follower The follower.
 * @return That time.
 */
[[nodiscard]] mad_instant mad_follower_since(const mad_follower *follower);

/**
 * Whether a bridge has had no contact with any other for a while.
 *
 * @param follower The follower.
 * @return Whether it is cut off.
 */
[[nodiscard]] bool mad_follower_is_cut_off(const mad_follower *follower);

/**
 * Whether a bridge stays out of the system, because bridges of another version
 * run it.
 *
 * @param follower The follower.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_follower_yields(const mad_follower *follower);

#ifdef __cplusplus
}
#endif
