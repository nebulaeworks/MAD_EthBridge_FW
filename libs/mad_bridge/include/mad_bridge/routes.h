/**
 * @file
 * The frame size of every stream and the delay of every route: section 6 of
 * the transport specification. All of it follows from the shared state.
 */

#pragma once

#include "mad_bridge/state.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Works out every frame size and delay again, and which routes are not
 * possible. A new route should be marked as refused before the first time. It
 * is then only accepted if none of the others suffers.
 *
 * @param state The state to change.
 */
void mad_routes_plan(mad_state *state);

/**
 * Whether every route that is not marked as refused is possible, all of them
 * together.
 *
 * @param state The state. Its frame sizes are worked out again.
 * @return Whether they are.
 */
[[nodiscard]] bool mad_routes_are_possible(mad_state *state);

/**
 * Takes the source away from every input. Inputs keep their align groups.
 *
 * @param state The state to change.
 */
void mad_routes_clear(mad_state *state);

/**
 * Forgets the routes to and from a card, and the align groups of its inputs.
 * Inputs of other cards keep theirs.
 *
 * @param state The state to change.
 * @param handle The card's handle.
 */
void mad_routes_drop_card(mad_state *state, mad_handle handle);

/**
 * Removes the entries of inputs that have neither a source nor an align group.
 *
 * @param state The state to change.
 */
void mad_routes_remove_unused(mad_state *state);

#ifdef __cplusplus
}
#endif
