/**
 * @file changes.h
 * @brief What the coordinator does when a controller writes to a card or to the
 * host, and whether that is allowed.
 */

#pragma once

#include <stdint.h>

#include "contract/card_registers.h"
#include "contract/command.h"
#include "queue.h"
#include "state/state.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a write to the host did, and what the coordinator has to do about it.
 */
typedef struct mad_host_change {
    /** Whether the write is not allowed. If so, nothing has changed. */
    bool is_refused;

    /** Whether the draft of the state has changed. */
    bool is_changed;

    /** Whether the write asks for a sample rate. */
    bool has_rate;

    /** Whether the write asks for the system to be turned on. */
    bool asks_power_on;

    /** Whether the write asks for the system to be turned off. */
    bool asks_power_off;
} mad_host_change;

/**
 * What a write to a card did.
 */
typedef struct mad_card_change {
    /** How the write went. */
    mad_result result;

    /** Whether it changes a setting that the card's use depends on. */
    bool is_changed;
} mad_card_change;

/**
 * Makes the changes that a write to the host asks for, if every accepted
 * route stays possible.
 *
 * @param state The draft of the state, which is changed.
 * @param capacity The smallest CAPACITY in the system.
 * @param command The command, which is addressed to the host.
 * @return What it did.
 */
[[nodiscard]] mad_host_change mad_changes_for_host(mad_state *state,
                                                   uint8_t capacity,
                                                   const mad_command *command);

/**
 * Decides whether a write to a card is accepted, and queues it if it is.
 *
 * @param queue The commands that wait to be written to cards.
 * @param held The state that is held.
 * @param settings What is remembered about the card's settings, or nullptr if
 * nothing is.
 * @param entry The card.
 * @param command The command.
 * @return What it did.
 */
[[nodiscard]] mad_card_change
mad_changes_for_card(mad_command_queue *queue, const mad_state *held,
                     const mad_card_settings *settings,
                     const mad_state_card *entry, const mad_command *command);

/**
 * Ends the default setup, because someone has chosen something else.
 *
 * @param state The state to change.
 */
void mad_changes_end_defaults(mad_state *state);

#ifdef __cplusplus
}
#endif
