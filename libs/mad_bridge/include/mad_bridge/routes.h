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

#ifdef __cplusplus
}
#endif
