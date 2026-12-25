/**
 * @file
 * The commands that a bridge is carrying out on its own card, and that have to
 * wait for the I2C bus.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/card.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Commands that can wait for the card. Others have to be repeated by whoever
 * sent them. The last place is kept for the bridge's own controller. */
constexpr size_t MAD_JOBS_MAX = 8;

/**
 * Who wants to know how a command went.
 */
typedef struct mad_asker {
    /** The place of its record in mad_coordination::records, or
     * MAD_OWN_CONTROLLER. */
    uint8_t record;
} mad_asker;

/** Stands for the bridge's own controller, whose commands have no record. */
constexpr uint8_t MAD_OWN_CONTROLLER = UINT8_MAX;

/**
 * A command that waits for the card.
 */
typedef struct mad_card_job {
    /** Who wants to know how it went. */
    mad_asker asker;

    /** What to do. */
    mad_transfer transfer;
} mad_card_job;

/**
 * The commands that wait for the card.
 */
typedef struct mad_requests {
    /** How many there are. */
    uint8_t count;

    /** Whether the card has been asked for the first of them. */
    bool is_begun;

    /** The commands, in order. */
    mad_card_job jobs[MAD_JOBS_MAX];

    /** Whether a command from the bridge's own controller has ended, and the
     * controller has not been told. */
    bool has_own_reply;

    /** How that one went. */
    mad_command_reply own_reply;
} mad_requests;

#ifdef __cplusplus
}
#endif
