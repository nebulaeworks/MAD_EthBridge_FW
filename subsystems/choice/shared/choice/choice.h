/**
 * @file choice.h
 * @brief Which state a bridge holds, and whether it has to fetch another one.
 */

#pragma once

#include <stdint.h>

#include "base/types.h"
#include "peers/peers.h"
#include "state/state.h"
#include "state/store.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a bridge has decided about the states that it has seen.
 */
typedef struct mad_choice {
    /** How many BRIDGE messages it has sent to its new coordinator, to say what
     * it holds before it takes a better state. */
    uint8_t introductions;

    /** Whether it is a coordinator that is still looking for a better state
     * than its own. */
    bool adopting;

    /** The version of a state that it did not take, which is not worth asking
     * for again. */
    mad_state_version turned_down;
} mad_choice;

/**
 * What kind of state a bridge holds itself.
 *
 * @param store The bridge's store.
 * @return The kind.
 */
[[nodiscard]] mad_state_kind mad_choice_own_kind(const mad_store *store);

/**
 * Whether a bridge first has to tell its new coordinator what it holds, before
 * it takes that one's state, because that is of a better kind. The coordinator
 * may have to give back settings to its card.
 *
 * @param choice What the bridge has decided.
 * @param store The bridge's store.
 * @param peers The peers.
 * @param follows The coordinator that it follows.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_choice_introduces_itself(const mad_choice *choice,
                                                const mad_store *store,
                                                const mad_peers *peers,
                                                mad_bridge_id follows);

/**
 * Notes that a BRIDGE message has been sent to the new coordinator.
 *
 * @param choice What the bridge has decided.
 */
void mad_choice_introduced(mad_choice *choice);

/**
 * Notes that the bridge has begun to follow a coordinator.
 *
 * @param choice What the bridge has decided.
 */
void mad_choice_begin_following(mad_choice *choice);

/**
 * Notes that the bridge has become coordinator, so that it looks for a better
 * state than its own.
 *
 * @param choice What the bridge has decided.
 */
void mad_choice_begin_coordinating(mad_choice *choice);

/**
 * Finds a peer whose state the coordinator has to fetch, because it may have
 * to replace its own.
 *
 * @param choice What the coordinator has decided.
 * @param store Its store.
 * @param peers The peers.
 * @param own The coordinator's own ID.
 * @param link_up Whether the link is up.
 * @return The peer, or nullptr if there is none.
 */
[[nodiscard]] const mad_peer *
mad_choice_find_state(const mad_choice *choice, const mad_store *store,
                      const mad_peers *peers, mad_bridge_id own, bool link_up);

/**
 * Whether the state that has just arrived is to replace the coordinator's
 * own. A chosen state wins over one that is not, but only if it lists every
 * card that is there.
 *
 * @param store The coordinator's store, which has every part of the state.
 * @param peers The peers.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_choice_takes_over(const mad_store *store,
                                         const mad_peers *peers);

/**
 * Notes that a state is not to be asked for again.
 *
 * @param choice What the bridge has decided.
 * @param version The version of that state.
 */
void mad_choice_turn_down(mad_choice *choice, mad_state_version version);

/**
 * Whether the coordinator is still looking for a better state than its own.
 *
 * @param choice What the bridge has decided.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_choice_is_adopting(const mad_choice *choice);

/**
 * Notes that the coordinator has found no better state.
 *
 * @param choice What the bridge has decided.
 */
void mad_choice_stop_adopting(mad_choice *choice);

#ifdef __cplusplus
}
#endif
