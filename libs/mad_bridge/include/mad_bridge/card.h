/**
 * @file
 * A bridge's own card: powering it, identifying it, watching its STATUS and
 * resetting it if it stops answering. This covers steps 1 to 5 of the card
 * lifecycle in section 8 of the card contract.
 */

#pragma once

#include <stdint.h>

#include "mad_bridge/action.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * How far a card has got.
 */
typedef enum mad_card_phase {
    /** There is no card. */
    MAD_CARD_ABSENT,

    /** Power is on, or about to be, and the card is held in reset. */
    MAD_CARD_POWERING,

    /** Waiting for the card to answer with its identity. */
    MAD_CARD_IDENTIFYING,

    /** Waiting for the card to set READY. */
    MAD_CARD_STARTING,

    /** The card is READY. */
    MAD_CARD_RUNNING
} mad_card_phase;

/**
 * What a bridge knows about its card.
 */
typedef struct mad_card {
    /** How far the card has got. */
    mad_card_phase phase;

    /** Whether V_BUS is on. */
    bool powered;

    /** Whether a card was removed, and its power is still to be cut. */
    bool power_off_due;

    /** Whether it has stopped answering, and is still to be reset. */
    bool reset_due;

    /** How many reads and writes in a row it has not answered, since it last
     * did. */
    uint8_t missed;

    /** Whether a read or write has been asked for and has not finished. */
    bool busy;

    /** Whether the unfinished one was meant for a card that has gone. */
    bool stale;

    /** Bits of INT_FLAGS that have been seen and are still to be
     * cleared. */
    uint16_t flags_to_clear;

    /** When there is next something to do. */
    mad_instant next_step;

    /** When the time limits for answering and becoming READY began. */
    mad_instant started;

    /** Its identity registers, all 0 until it has answered. */
    mad_card_identity identity;

    /** Its STATUS register, 0 while it does not answer. */
    uint16_t status;

    /** Bit n is set for card fault reason n. */
    uint16_t faults;

    /** Changes whenever the card or the bridge restarts. */
    uint16_t restarts;
} mad_card;

/**
 * Starts with no card.
 *
 * @param card The card to set up.
 * @param restarts The restart count to begin from, chosen at random.
 */
void mad_card_start(mad_card *card, uint16_t restarts);

/**
 * Says whether a card is plugged in.
 *
 * @param card The card.
 * @param now The current time.
 * @param present Whether PRESENT_N is low.
 */
void mad_card_set_present(mad_card *card, mad_instant now, bool present);

/**
 * Finds the next thing to do for the card.
 *
 * @param card The card.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was anything to do.
 */
[[nodiscard]] bool mad_card_poll(mad_card *card, mad_instant now,
                                 mad_action *action);

/**
 * Takes the result of a MAD_ACTION_CARD_READ or MAD_ACTION_CARD_WRITE.
 *
 * @param card The card.
 * @param now The current time.
 * @param answered Whether the card answered.
 * @param values The registers read. Not used after a write, or if the card
 * did not answer.
 */
void mad_card_done(mad_card *card, mad_instant now, bool answered,
                   const uint16_t *values);

/**
 * When mad_card_poll() next has something to do.
 *
 * @param card The card.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_card_next_poll(const mad_card *card);

#ifdef __cplusplus
}
#endif
