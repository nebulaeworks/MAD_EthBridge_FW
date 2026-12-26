/**
 * @file rate.h
 * @brief Which sample rate the system runs at, and when a change of rate is
 * over.
 */

#pragma once

#include <stdint.h>

#include "base/types.h"
#include "memory/memory.h"
#include "peers/peers.h"
#include "state/state.h"
#include "wire/wire.h"
#include "writes/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What the coordinator remembers about the sample rate.
 */
typedef struct mad_rate {
    /** Whether a user has asked for a rate, so that it is picked again. */
    bool requested;

    /** Whether the current rate has been applied by every bridge yet. */
    bool applies;

    /** When the current rate began to apply. */
    mad_instant since;
} mad_rate;

/**
 * What the sample rate depends on in the bridge, which it puts together when
 * it asks.
 */
typedef struct mad_rate_world {
    /** The peers. */
    const mad_peers *peers;

    /** What is remembered about cards. */
    const mad_memory *memory;

    /** What the memory has to know about the bridge. */
    mad_memory_world memory_world;

    /** The commands that wait to be written to cards. */
    const mad_command_queue *queue;

    /** What the coordinator says about itself. */
    const mad_bridge_message *own;

    /** Whether the coordinator's own card has only just been added. */
    bool own_is_newcomer;

    /** The current time. */
    mad_instant now;

    /** Whether a new state is waiting to be applied. */
    bool next_waiting;
} mad_rate_world;

/**
 * Picks the sample rate for the state, and notes whether a change of rate is
 * going on. The rate only changes if there is a reason to, because that
 * interrupts the audio.
 *
 * @param rate What the coordinator remembers about the rate.
 * @param world What the rate depends on.
 * @param state The state, with its cards and routes up to date.
 * @param is_startup Whether startup has just been completed.
 * @return Whether the state changed.
 */
[[nodiscard]] bool mad_rate_review(mad_rate *rate, const mad_rate_world *world,
                                   mad_state *state, bool is_startup);

/**
 * Notes whether a user has asked for a rate. Once one has, that stays noted
 * until the rate is picked.
 *
 * @param rate What the coordinator remembers about the rate.
 * @param asked Whether a user has just asked.
 */
void mad_rate_ask(mad_rate *rate, bool asked);

/**
 * Forgets any request and any change that is going on.
 *
 * @param rate What the coordinator remembers about the rate.
 */
void mad_rate_reset(mad_rate *rate);

#ifdef __cplusplus
}
#endif
