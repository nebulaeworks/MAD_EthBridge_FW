/**
 * @file
 * What the card contract says about a card: its identity registers and the
 * settings that survive a restart.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Mixer inputs that have a gain and a pan. */
constexpr size_t MAD_MIXER_INPUTS = 15;

/**
 * A card's identity registers. All 0 until the card has been identified.
 */
typedef struct mad_card_identity {
    /** The type of card. */
    uint16_t id;

    /** The contract version it follows. */
    uint16_t contract;

    /** Its capability flags. */
    uint16_t caps;

    /** The sample rates it supports. */
    uint16_t rates;

    /** How many inputs it has. */
    uint16_t input_count;
} mad_card_identity;

/**
 * The card settings that survive a restart, as their card registers hold
 * them.
 */
typedef struct mad_card_settings {
    /** 1 = enabled. */
    uint16_t enable;

    /** 1 = muted. */
    uint16_t mute;

    /** One bit per input. */
    uint16_t input_enable;

    /** Left gain. */
    uint16_t gain_left;

    /** Right gain. */
    uint16_t gain_right;

    /** Gain of each mixer input. 0 unless the card is a mixer. */
    uint16_t input_gain[MAD_MIXER_INPUTS];

    /** Pan of each mixer input. 0 unless the card is a mixer. */
    uint16_t input_pan[MAD_MIXER_INPUTS];
} mad_card_settings;

#ifdef __cplusplus
}
#endif
