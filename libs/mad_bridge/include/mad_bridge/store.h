/**
 * @file
 * A bridge's copy of the shared state: the one in effect, the next one
 * waiting for its time to come, and the parts of one still arriving.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/state.h"
#include "mad_bridge/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The parts of a state that have arrived so far.
 */
typedef struct mad_assembly {
    /** Whether any have, and more are to come. */
    bool active;

    /** The version they are part of. */
    mad_state_version version;

    /** The request they reply to, or 0 for a STATE message. */
    uint16_t request_id;

    /** When that version applies. */
    mad_shared_time apply_at;

    /** How many parts there are. */
    uint8_t parts;

    /** How many have arrived. */
    uint8_t arrived;

    /** Whether each part has arrived. */
    bool has_part[MAD_STATE_PARTS_MAX];

    /** Bytes in the parts that have arrived. */
    size_t size;

    /** The parts, in order. All but the last are full, so once they have all
     * arrived there are no gaps. */
    uint8_t bytes[MAD_STATE_PARTS_MAX * MAD_STATE_PART_SIZE];
} mad_assembly;

/**
 * A bridge's copy of the shared state.
 */
typedef struct mad_store {
    /** The state in effect. */
    mad_state current;

    /** The state that replaces it, if next_waiting is set. */
    mad_state next;

    /** Whether next is waiting for its time to come. */
    bool next_waiting;

    /** What the coordinator is changing, if has_draft is set. */
    mad_state draft;

    /** Whether there is a draft. */
    bool has_draft;

    /** The parts of a state that have arrived so far. */
    mad_assembly assembly;
} mad_store;

/**
 * The newest state the bridge holds, whether or not it is in effect yet.
 *
 * @param store The bridge's copy.
 * @return The state. Its version is all zeros if the bridge holds none.
 */
[[nodiscard]] const mad_state *mad_store_held(const mad_store *store);

/**
 * Whether the bridge holds an established state, rather than a new one or
 * none.
 *
 * @param store The bridge's copy.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_store_is_established(const mad_store *store);

/**
 * Takes one part of a state. A part of a different version, or for a
 * different request, starts again from nothing.
 *
 * @param store The bridge's copy.
 * @param part The part, from mad_read_state_part().
 * @param request_id The request it replies to, or 0 for a STATE message.
 * @return Whether every part has now arrived.
 */
[[nodiscard]] bool mad_store_take_part(mad_store *store,
                                       const mad_state_part *part,
                                       uint16_t request_id);

/**
 * Holds the state whose parts have all arrived. A bridge that holds an
 * established state refuses a new one.
 *
 * @param store The bridge's copy.
 * @return Whether the state is now held.
 */
bool mad_store_finish(mad_store *store);

/**
 * Gives up on a state that is still arriving.
 *
 * @param store The bridge's copy.
 */
void mad_store_abandon(mad_store *store);

/**
 * Prepares a state for changes, starting from the newest one held. It only
 * counts once mad_store_commit() is called. Until then, calling this again
 * returns the same draft with its changes.
 *
 * @param store The bridge's copy.
 * @return The state to change.
 */
[[nodiscard]] mad_state *mad_store_draft(mad_store *store);

/**
 * Holds the draft as the next state, in place of any that is still waiting.
 *
 * @param store The bridge's copy, which has a draft.
 */
void mad_store_commit(mad_store *store);

/**
 * Drops the draft, if there is one.
 *
 * @param store The bridge's copy.
 */
void mad_store_drop_draft(mad_store *store);

/**
 * Puts the next state into effect.
 *
 * @param store The bridge's copy.
 */
void mad_store_apply(mad_store *store);

#ifdef __cplusplus
}
#endif
