/**
 * @file
 * The default setup, which lets a system without a controller play: section 8
 * of the card contract. All of it follows from the shared state.
 */

#pragma once

#include "mad_bridge/state.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What the default setup writes to a card.
 */
typedef struct mad_defaults {
    /** ENABLE. */
    uint16_t enable;

    /** INPUT_ENABLE. */
    uint16_t input_enable;
} mad_defaults;

/**
 * Whether the default setup is in charge: startup is complete, the system is
 * on, and no user has decided otherwise.
 *
 * @param state The state.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_defaults_are_used(const mad_state *state);

/**
 * Whether a card is present and has started without a fault.
 *
 * @param card The card.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_card_works(const mad_state_card *card);

/**
 * Whether a card is one that this library can work with, as far as is known.
 *
 * @param card The card.
 * @return Whether it is. A card that has not been identified is not.
 */
[[nodiscard]] bool mad_card_is_compatible(const mad_state_card *card);

/**
 * Adds the routes that the default setup is missing, without disturbing those
 * that are there. It begins again if it needs another mixer. If anything may
 * have changed, mad_routes_plan() has to follow.
 *
 * @param state The state to change, for which the default setup is in charge.
 * @param capacity The smallest CAPACITY in the system, which limits how many
 * routes it can have.
 * @param new_mixer A mixer that has just been added and works, or 0. It is used
 * if the one that is in use does not work.
 */
void mad_defaults_add_routes(mad_state *state, uint8_t capacity,
                             mad_handle new_mixer);

/**
 * What the default setup writes to a card.
 *
 * @param state The state, for which the default setup is in charge.
 * @param card The card's entry in it.
 * @return The values.
 */
[[nodiscard]] mad_defaults mad_defaults_for(const mad_state *state,
                                            const mad_state_card *card);

#ifdef __cplusplus
}
#endif
