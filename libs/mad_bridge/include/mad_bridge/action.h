/**
 * @file
 * What a bridge asks the hardware, or the simulator, to do.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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
     * power goes on until a MAD_ACTION_CARD_RESET says otherwise. */
    MAD_ACTION_CARD_POWER,

    /** Pull RESET_N low if mad_action::on is set, else release it. */
    MAD_ACTION_CARD_RESET,

    /** Read the card's registers, then always call
     * mad_bridge_card_done(), even if the card did not answer. */
    MAD_ACTION_CARD_READ,

    /** Write mad_action::value to one of the card's registers, then always
     * call mad_bridge_card_done(), even if the card did not answer. */
    MAD_ACTION_CARD_WRITE
} mad_action_kind;

/**
 * One thing to do. The fields that matter depend on the kind.
 */
typedef struct mad_action {
    /** What to do. */
    mad_action_kind kind;

    /** Whether to switch on, for power and reset. */
    bool on;

    /** The first register to read, or the one to write. */
    uint8_t address;

    /** How many registers to read. */
    uint8_t count;

    /** What to write. */
    uint16_t value;

    /** Bytes in frame. */
    size_t frame_size;

    /** The Ethernet frame to send, without its checksum. */
    uint8_t frame[MAD_CONTROL_FRAME_MAX];
} mad_action;

#ifdef __cplusplus
}
#endif
