/**
 * @file
 * The Host registers, as one controller reads them.
 */

#pragma once

#include <stdint.h>

#include "controller/controller.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Selects a card for a controller.
 *
 * @param world What the controller's bridge knows.
 * @param selection The controller's selections. Nothing changes if there is no
 * such card.
 * @param index The card's place among those that are present, from 0.
 * @return Whether there is one.
 */
[[nodiscard]] bool mad_host_select_card(const mad_controller_world *world,
                                        mad_selection *selection,
                                        uint16_t index);

/**
 * Reads a Host register.
 *
 * @internal
 * What users have asked for is read from the newest state that the bridge
 * holds, and everything else from the one in effect.
 *
 * @param world What the controller's bridge knows.
 * @param selection The controller's selections.
 * @param address The register, see mad_host_register.
 * @return Its value, or 0 if there is no such register or it can't be read.
 * That includes ROUTE_APPLY, which is about the controller's own last route.
 */
[[nodiscard]] uint16_t mad_host_read(const mad_controller_world *world,
                                     const mad_selection *selection,
                                     uint8_t address);

#ifdef __cplusplus
}
#endif
