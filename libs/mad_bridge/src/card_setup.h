/**
 * @file
 * Setting up a card that is READY: its sample rate, clocks and settings, and
 * whether it is muted. Everything is worked out by comparing what the card
 * should hold with what it does hold, so it does not matter why they differ.
 */

#pragma once

#include "mad_bridge/action.h"
#include "mad_bridge/card.h"

/**
 * Something to do for a card, and when.
 */
typedef struct mad_card_task {
    /** What to do. */
    mad_card_work work;

    /** The earliest time to do it, or MAD_NEVER if there is nothing. */
    mad_instant from;
} mad_card_task;

/**
 * Whether a card follows a contract version that this library supports.
 *
 * @param card The card.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_card_is_supported(const mad_card *card);

/**
 * Whether a card should be locked to its clocks, and is not.
 *
 * @param card The card.
 * @return Whether that is so.
 */
[[nodiscard]] bool mad_card_awaits_lock(const mad_card *card);

/**
 * Notes what the common registers of a card hold that has just become READY.
 *
 * @param card The card.
 * @param values The registers, from address 0.
 */
void mad_card_learn(mad_card *card, const uint16_t *values);

/**
 * Notes that a write is about to change some of a mixer's settings, so that the
 * setup does not write them again.
 *
 * @param card The card.
 * @param transfer The write.
 */
void mad_card_expect_write(mad_card *card, const mad_transfer *transfer);

/**
 * Finds the next thing that the card's setup needs.
 *
 * @param card The card.
 * @return What to do, and when.
 */
[[nodiscard]] mad_card_task mad_card_next_task(const mad_card *card);

/**
 * Begins a task from mad_card_next_task(), whose time has come.
 *
 * @param card The card.
 * @param now The current time.
 * @param work What to do.
 * @param action Where to put what the hardware has to do.
 */
void mad_card_begin_task(mad_card *card, mad_instant now, mad_card_work work,
                         mad_action *action);

/**
 * Takes the result of a task that used the bus, if the card answered.
 *
 * @param card The card.
 * @param now The current time.
 * @param work What was done.
 * @param values The registers that were read, if any.
 */
void mad_card_finish_task(mad_card *card, mad_instant now, mad_card_work work,
                          const uint16_t *values);
