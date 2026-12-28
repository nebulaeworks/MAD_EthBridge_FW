/**
 * @file
 * How the parts of the coordinator call each other. Each part has its own
 * file, and the rest of the library only sees coordinator.h.
 */

#pragma once

#include "broadcast.h"
#include "coordinator/coordinator.h"
#include "places.h"
#include "rate.h"
#include "setup.h"

/**
 * Brings the card list up to date with what the bridges say, and gives every
 * bridge and card its place.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @param state The state to change.
 * @return Whether anything changed.
 */
[[nodiscard]] bool mad_roster_update(mad_coordinator *coordinator,
                                     const mad_coordinator_world *world,
                                     mad_state *state);

/**
 * Shows which cards have an input that does not receive its stream.
 *
 * @param world What the coordinator depends on.
 * @param state The state to change, whose card list is up to date.
 * @return Whether anything changed.
 */
[[nodiscard]] bool mad_roster_show_faults(const mad_coordinator_world *world,
                                          mad_state *state);

/**
 * Whether startup can be declared complete. It does not wait for bridges or
 * cards that there is no room for.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @param state The state, with its card list up to date.
 * @return Whether it can.
 */
[[nodiscard]] bool
mad_roster_startup_is_over(const mad_coordinator *coordinator,
                           const mad_coordinator_world *world,
                           const mad_state *state);

/**
 * Forgets which cards are new, because that was about another state.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 */
void mad_coordinator_forget_newcomers(mad_coordinator *coordinator,
                                      const mad_coordinator_world *world);

/**
 * Puts together what the setup depends on.
 *
 * @param coordinator The coordinator's work.
 * @param world What the coordinator depends on.
 * @return That.
 */
[[nodiscard]] mad_setup_world
mad_coordinator_setup_world(mad_coordinator *coordinator,
                            const mad_coordinator_world *world);

/**
 * Puts together what the sample rate depends on.
 *
 * @param coordinator The coordinator's work.
 * @param world What the coordinator depends on, with what the bridge says
 * about its own card.
 * @return That.
 */
[[nodiscard]] mad_rate_world
mad_coordinator_rate_world(const mad_coordinator *coordinator,
                           const mad_coordinator_world *world);
