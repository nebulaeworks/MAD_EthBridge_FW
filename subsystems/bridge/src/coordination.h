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
#include "coordinator/coordinator.h"
#include "follower/follower.h"
#include "peers/peers.h"
#include "state/state.h"
#include "sync/sync.h"
#include "wire/wire.h"
#include "writes/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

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

    /** What it has asked for, and is sending to others. */
    mad_sync sync;

    /** Its work as coordinator. */
    mad_coordinator coordinator;
} mad_coordination;

#ifdef __cplusplus
}
#endif
