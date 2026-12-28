/**
 * @file
 * What the plan and the reports of the streams both have to know.
 */

#pragma once

#include "streams/streams.h"

/**
 * Whether a route's stream is expected to arrive: its source is there and
 * enabled.
 *
 * @param world What the streams depend on.
 * @param state The state that has the route.
 * @param route The route.
 * @return Whether it is, as far as this bridge knows.
 */
[[nodiscard]] bool mad_streams_is_expected(const mad_streams_world *world,
                                           const mad_state *state,
                                           const mad_state_route *route);
