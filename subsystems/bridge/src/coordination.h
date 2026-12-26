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
#include "follower/follower.h"
#include "peers/peers.h"
#include "places/places.h"
#include "rate/rate.h"
#include "setup/setup.h"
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

    /** How it gives the cards the settings that they should have. */
    mad_setup setup;

    /** Which bridges and cards have room, and how large the system may
     * become. */
    mad_places places;

    /** Whether it has been asked to turn the system on. That waits until every
     * bridge has turned its card off. */
    bool power_on_due;

    /** What it remembers about the sample rate. */
    mad_rate rate;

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
    /** Which coordinator it follows, and when it takes over. */
    mad_follower follower;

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
