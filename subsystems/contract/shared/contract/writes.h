/**
 * @file
 * What a command writes to a card. A command is only looked at, so none of this
 * depends on a bridge.
 */

#pragma once

#include <stdint.h>

#include "contract/command.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a command writes to a card.
 */
typedef struct mad_write_use {
    /** Whether no controller may write it. */
    bool is_refused;

    /** Whether only the coordinator may have it written. */
    bool needs_coordinator;

    /** Whether the card's setup can't write it all by itself, or not in one
     * transfer. */
    bool needs_transfer;
} mad_write_use;

/**
 * Whether there are registers at the addresses that a command is for.
 *
 * @param command The command.
 * @return Whether there are.
 */
[[nodiscard]] bool mad_write_is_in_range(const mad_command *command);

/**
 * Finds what a command writes to a register.
 *
 * @param command The command, which writes.
 * @param address The register.
 * @param value Where to put it. Left alone if the command does not write it.
 * @return Whether the command writes that register.
 */
bool mad_write_find(const mad_command *command, uint8_t address,
                    uint16_t *value);

/**
 * Finds out what a command writes to a card.
 *
 * @param command The command. One that reads writes nothing, but is refused if
 * there are no such registers.
 * @param caps The CAPS of the card.
 * @return What it writes.
 */
[[nodiscard]] mad_write_use mad_write_examine(const mad_command *command,
                                              uint16_t caps);

#ifdef __cplusplus
}
#endif
