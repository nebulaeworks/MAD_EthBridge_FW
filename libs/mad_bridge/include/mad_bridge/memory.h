/**
 * @file
 * What a bridge remembers about the settings of other bridges' cards, so that
 * they can be given back after a restart. Section 7 of the transport
 * specification has the rules.
 */

#pragma once

#include <stdint.h>

#include "mad_bridge/state.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The last known settings of one card.
 */
typedef struct mad_remembered {
    /** The bridge that it was plugged into. */
    mad_bridge_id bridge;

    /** Its card ID. */
    uint16_t card_id;

    /** Whether they come from its own bridge, since this one began to follow
     * its coordinator. Otherwise they come from a GET_STATE reply. */
    bool reported;

    /** Whether the coordinator still has to give them back, because they belong
     * to its state and the card's bridge has come from a lesser one. Until
     * then, what that bridge says does not replace them. */
    bool give_back;

    /** Whether that includes the volume and the like. If not, someone has
     * changed those, and only ENABLE and INPUT_ENABLE are given back. */
    bool give_all;

    /** The settings. */
    mad_card_settings settings;
} mad_remembered;

/**
 * The last known settings of every card.
 */
typedef struct mad_memory {
    /** Entries in use in cards. */
    uint16_t count;

    /** The cards, in order of bridge ID. */
    mad_remembered cards[MAD_CARDS_MAX];
} mad_memory;

#ifdef __cplusplus
}
#endif
