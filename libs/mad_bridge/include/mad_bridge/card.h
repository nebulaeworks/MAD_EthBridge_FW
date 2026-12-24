/**
 * @file
 * A bridge's own card: powering it, identifying it, giving it its settings and
 * its clocks, watching its STATUS and resetting it if it stops answering. This
 * is the card lifecycle in section 8 of the card contract.
 */

#pragma once

#include <stdint.h>

#include "mad_bridge/action.h"
#include "mad_bridge/settings.h"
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
 * The things a bridge does with a card that answers.
 */
typedef enum mad_card_work : uint8_t {
    /** Nothing. */
    MAD_WORK_NONE,

    /** Read the common registers. */
    MAD_WORK_READ,

    /** Clear INT_FLAGS. */
    MAD_WORK_CLEAR_FLAGS,

    /** Read the mixer registers. */
    MAD_WORK_READ_MIXER,

    /** Stop the clocks. */
    MAD_WORK_STOP_CLOCKS,

    /** Start the clocks. */
    MAD_WORK_START_CLOCKS,

    /** Write RATE. */
    MAD_WORK_WRITE_RATE,

    /** Write the gain of every mixer input. */
    MAD_WORK_WRITE_INPUT_GAINS,

    /** Write the pan of every mixer input. */
    MAD_WORK_WRITE_INPUT_PANS,

    /** Write INPUT_ENABLE. */
    MAD_WORK_WRITE_INPUT_ENABLE,

    /** Write CONTROL, both gains and MUTE, which are next to each other. */
    MAD_WORK_WRITE_LEVELS
} mad_card_work;

/**
 * What the rest of the system asks of a card, whatever its settings.
 */
typedef struct mad_card_orders {
    /** The sample rate, in units of 100 Hz, or 0 if there is none yet. */
    uint16_t rate;

    /** The rates that the bridge supports, in the format of RATES. */
    uint16_t bridge_rates;

    /** Whether the clocks may be started. They keep running if this ends. */
    bool may_start_clocks;

    /** Whether the card may be heard, once it is ready for that. */
    bool audible;
} mad_card_orders;

/**
 * What a card's registers hold, as far as the bridge knows.
 */
typedef struct mad_card_registers {
    /** Whether all of them have been read since the card last restarted. */
    bool complete;

    /** CONTROL. */
    uint16_t control;

    /** RATE. */
    uint16_t rate;

    /** The settings, apart from ENABLE. */
    mad_card_settings settings;
} mad_card_registers;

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

    /** The read or write that has been asked for and has not finished. */
    mad_card_work doing;

    /** Whether that was meant for a card that has gone, or has been reset. */
    bool stale;

    /** One bit for each kind of write that has failed, so that the card may
     * not hold what it was sent. */
    uint16_t unsure;

    /** When to use the bus again after the card has not answered. */
    mad_instant retry_at;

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

    /** What the rest of the system asks of it. */
    mad_card_orders orders;

    /** Its settings. */
    mad_own_settings own;

    /** Whether it is a new card, whose settings are the values that it came
     * with. They count as its settings once they have been read. */
    bool is_new;

    /** What its registers hold. */
    mad_card_registers registers;

    /** Whether its clocks are running. */
    bool clocks_on;

    /** Whether it has been told to mute, and has not confirmed that. */
    bool muting;

    /** When it began to mute. */
    mad_instant muted_at;

    /** When the time limit for locking to the clocks began. */
    mad_instant lock_from;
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
 * Says what the rest of the system asks of the card.
 *
 * @param card The card.
 * @param orders What it asks.
 */
void mad_card_set_orders(mad_card *card, const mad_card_orders *orders);

/**
 * What the rest of the system should know about the card's STATUS.
 *
 * @param card The card.
 * @return STATUS, but without CLOCK_LOCK while the clocks still run at a rate
 * that they are about to leave.
 */
[[nodiscard]] uint16_t mad_card_status(const mad_card *card);

/**
 * Whether the bridge knows the settings of the card that is there.
 *
 * @param card The card.
 * @return Whether it does. If not, they are lost, or there is no card.
 */
[[nodiscard]] bool mad_card_knows_settings(const mad_card *card);

/**
 * Whether the card is waiting for mad_card_restore(). It stays disabled until
 * then.
 *
 * @param card The card.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_card_needs_settings(const mad_card *card);

/**
 * Gives the card back the settings that it had, or says that it is a new
 * card.
 *
 * @param card The card, which needs them.
 * @param settings The settings, or nullptr for a new card.
 */
void mad_card_restore(mad_card *card, const mad_card_settings *settings);

/**
 * Changes the card's settings, as a write to its registers does.
 *
 * @param card The card.
 * @param address The first register.
 * @param values What to write.
 * @param count How many registers.
 */
void mad_card_write(mad_card *card, uint8_t address, const uint16_t *values,
                    uint8_t count);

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
