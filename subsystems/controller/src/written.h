/**
 * @file
 * What a controller has written, and what has not taken effect yet.
 */

#pragma once

#include <stdint.h>

#include "controller/controller.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Notes what the bridge's controller has written, if that takes a while to
 * take effect.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param command The command, which has been accepted.
 */
void mad_written_note(mad_controller *controller,
                      const mad_controller_world *world,
                      const mad_command *command);

/**
 * Forgets the values that have taken effect by now, or that never will.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
void mad_written_compare(mad_controller *controller,
                         const mad_controller_world *world);

/**
 * Whether there is room for everything that a command can write.
 *
 * @param controller The controller.
 * @return Whether there is.
 */
[[nodiscard]] bool mad_written_has_room(const mad_controller *controller);

/**
 * When the next value is forgotten, whether or not it has taken effect.
 *
 * @param controller The controller.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant
mad_written_next_end(const mad_controller *controller);

/**
 * Reads a Host register for the bridge's controller, with what it has written.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param address The register.
 * @return Its value.
 */
[[nodiscard]] uint16_t mad_written_read_host(const mad_controller *controller,
                                             const mad_controller_world *world,
                                             uint8_t address);

/**
 * Puts what the bridge's controller has written to a card into a reply.
 *
 * @param controller The controller.
 * @param command The command, which reads registers of a card.
 * @param reply The reply to change.
 */
void mad_written_show(const mad_controller *controller,
                      const mad_command *command, mad_command_reply *reply);

#ifdef __cplusplus
}
#endif
