/**
 * @file
 * What a bridge asks of its card.
 */

#pragma once

#include <stdint.h>

#include "contract/command.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The kinds of card action.
 */
typedef enum mad_card_action_kind {
    /** Switch V_BUS to match mad_card_action::on. RESET_N is low from before
     * power goes on until a MAD_CARD_ACTION_RESET says otherwise, and the
     * clocks are stopped until a MAD_CARD_ACTION_CLOCKS does. */
    MAD_CARD_ACTION_POWER,

    /** Pull RESET_N low if mad_card_action::on is set, else release it. */
    MAD_CARD_ACTION_RESET,

    /** Start MCLK, BCLK and LRCLK at mad_card_action::rate if
     * mad_card_action::on is set, in line with the sample numbers. Otherwise
     * stop them. While they run, steer them after shared time. */
    MAD_CARD_ACTION_CLOCKS,

    /** Read the card's registers, then always call
     * mad_bridge_card_done(), even if the card did not answer. */
    MAD_CARD_ACTION_READ,

    /** Write mad_card_action::values to the card's registers in one transfer,
     * then always call mad_bridge_card_done(), even if the card did not
     * answer. */
    MAD_CARD_ACTION_WRITE
} mad_card_action_kind;

/**
 * One thing to do with the card. The fields that matter depend on the kind.
 */
typedef struct mad_card_action {
    /** What to do. */
    mad_card_action_kind kind;

    /** Whether to switch on, for power, reset and clocks. */
    bool on;

    /** The first register to read or write. */
    uint8_t address;

    /** How many registers to read or write. */
    uint8_t count;

    /** The sample rate for the clocks, in units of 100 Hz. */
    uint16_t rate;

    /** What to write, up to MAD_VALUES_MAX registers. */
    uint16_t values[MAD_VALUES_MAX];
} mad_card_action;

#ifdef __cplusplus
}
#endif
