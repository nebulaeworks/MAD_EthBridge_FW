/**
 * @file
 * What a bridge remembers about coordinators: the one it follows, or its
 * own work if it is one itself. Section 7 of the transport specification
 * has the rules.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "choice/choice.h"
#include "peers/peers.h"
#include "state/state.h"
#include "sync/sync.h"
#include "wire/wire.h"
#include "writes/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A bridge's work as coordinator. It only matters while the bridge follows
 * itself.
 */
typedef struct mad_coordinator {
    /** The commands from controllers that write CONTROL or INPUT_ENABLE, in
     * the order in which it accepted them. */
    mad_command_queue queue;

    /** Whether one of them is on its way, as the request of MAD_USER_SETUP. */
    bool sends_queued;

    /** The place of that one in the queue. */
    uint8_t sent_at;

    /** Whether there is room for its own card. */
    mad_place own_place;

    /** Whether its own card has been added to the state, and has not been
     * looked at since. */
    bool own_is_newcomer;

    /** The smallest CAPACITY in the system. */
    uint8_t capacity;

    /** Whether it has been asked to turn the system on. That waits until every
     * bridge has turned its card off. */
    bool power_on_due;

    /** Whether a user has asked for a sample rate since it was last chosen. */
    bool rate_requested;

    /** Whether a rate change is in progress, and the new rate applies. */
    bool rate_applies;

    /** Since when it does. */
    mad_instant rate_since;

    /** When it became coordinator, or last took over a state. */
    mad_instant since;

    /** Whether its next change has to start a new generation. */
    bool new_generation;

    /** When to look again at whether the shared state needs to change. */
    mad_instant review_due;

    /** When its next announcement is due. */
    mad_instant announce_due;

    /** Whether it has announced itself yet. */
    bool has_announced;

    /** Its last announcement. */
    mad_coordinator_message announced;

    /** How many more times to send the newest state to all bridges. */
    uint8_t rounds;

    /** The next part to send. */
    uint8_t part;

    /** When to send it. */
    mad_instant part_due;

    /** When this round of sending it began. */
    mad_instant round_began;
} mad_coordinator;

/**
 * What a bridge remembers about coordinators.
 */
typedef struct mad_coordination {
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

    /** The highest generation number it has heard. */
    uint32_t highest_generation;

    /** The number it chose when it started, for the versions of states that it
     * makes as coordinator. */
    uint16_t session;

    /** When a bridge last appeared that was not there before. */
    mad_instant last_arrival;

    /** What it has decided about the states that it has seen. */
    mad_choice choice;

    /** What it has asked for, and is sending to others. */
    mad_sync sync;

    /** Its work as coordinator. */
    mad_coordinator coordinator;
} mad_coordination;

#ifdef __cplusplus
}
#endif
