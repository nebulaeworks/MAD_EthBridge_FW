/**
 * @file
 * What a bridge asks the hardware, or the simulator, to do.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/audio.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The kinds of action.
 */
typedef enum mad_action_kind {
    /** Send mad_action::frame on the network. */
    MAD_ACTION_SEND_FRAME,

    /** Switch V_BUS to match mad_action::on. RESET_N is low from before
     * power goes on until a MAD_ACTION_CARD_RESET says otherwise, and the
     * clocks are stopped until a MAD_ACTION_CARD_CLOCKS does. */
    MAD_ACTION_CARD_POWER,

    /** Pull RESET_N low if mad_action::on is set, else release it. */
    MAD_ACTION_CARD_RESET,

    /** Start MCLK, BCLK and LRCLK at mad_action::rate if mad_action::on is
     * set, in line with the sample numbers, and call mad_audio_restart().
     * Otherwise stop them. While they run, steer them after shared time. */
    MAD_ACTION_CARD_CLOCKS,

    /** Read the card's registers, then always call
     * mad_bridge_card_done(), even if the card did not answer. */
    MAD_ACTION_CARD_READ,

    /** Write mad_action::values to the card's registers in one transfer, then
     * always call mad_bridge_card_done(), even if the card did not answer. */
    MAD_ACTION_CARD_WRITE,

    /** Give mad_action::plan to mad_audio_set_plan(). */
    MAD_ACTION_AUDIO_PLAN,

    /** Call mad_audio_take_report(), and give the result to
     * mad_bridge_audio_report(). */
    MAD_ACTION_AUDIO_REPORT
} mad_action_kind;

/**
 * One thing to do. The fields that matter depend on the kind.
 */
typedef struct mad_action {
    /** What to do. */
    mad_action_kind kind;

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

    /** What the bridge's audio has to do from now on. */
    mad_audio_plan plan;

    /** Bytes in frame. */
    size_t frame_size;

    /** The Ethernet frame to send, without its checksum. */
    uint8_t frame[MAD_CONTROL_FRAME_MAX];
} mad_action;

#ifdef __cplusplus
}
#endif
