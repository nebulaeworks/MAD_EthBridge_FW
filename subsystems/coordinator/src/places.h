/**
 * @file places.h
 * @brief Which bridges and cards have room in the system, and how large it
 * may become.
 */

#pragma once

#include <stdint.h>

#include "coordinator/coordinator.h"

#include "notes.h"

#include "peers/peers.h"
#include "state/state.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Gives every bridge and every card a place in the system, or none if there is
 * no room. Each peer's place is set in its note.
 *
 * @param places What the coordinator has decided.
 * @param notes The notes, one for each entry of the list of peers.
 * @param peers The peers.
 * @param state The state, in which cards are listed.
 * @param own What the coordinator says about itself.
 */
void mad_places_assign(mad_places *places, mad_note *notes,
                       const mad_peers *peers, const mad_state *state,
                       const mad_bridge_message *own);

/**
 * The place of the coordinator's own card.
 *
 * @param places What the coordinator has decided.
 * @return Its place.
 */
[[nodiscard]] mad_place mad_places_own(const mad_places *places);

/**
 * The smallest CAPACITY in the system.
 *
 * @param places What the coordinator has decided.
 * @return That CAPACITY.
 */
[[nodiscard]] uint8_t mad_places_capacity(const mad_places *places);

#ifdef __cplusplus
}
#endif
