/**
 * @file
 * The commands that a coordinator has accepted, and that wait for their cards.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Commands to cards that a coordinator can have accepted and not sent yet. */
constexpr size_t MAD_QUEUE_MAX = 16;

/**
 * Commands in the order in which they were accepted. Only the functions below
 * change it.
 */
typedef struct mad_command_queue {
    /** The commands. */
    mad_command commands[MAD_QUEUE_MAX];

    /** How many there are. */
    uint8_t count;
} mad_command_queue;

/**
 * Adds a command at the end.
 *
 * @param queue The queue.
 * @param command The command.
 * @return Whether there was room for it.
 */
[[nodiscard]] bool mad_queue_add(mad_command_queue *queue,
                                 const mad_command *command);

/**
 * Removes one of them.
 *
 * @param queue The queue.
 * @param at Its place, from 0.
 */
void mad_queue_remove(mad_command_queue *queue, uint8_t at);

/**
 * Removes all of them.
 *
 * @param queue The queue.
 */
void mad_queue_clear(mad_command_queue *queue);

/**
 * How many commands there are.
 *
 * @param queue The queue.
 * @return That many.
 */
[[nodiscard]] uint8_t mad_queue_count(const mad_command_queue *queue);

/**
 * Looks up one of them.
 *
 * @param queue The queue.
 * @param at Its place, from 0, below mad_queue_count().
 * @return The command, which stays until the queue changes.
 */
[[nodiscard]] const mad_command *mad_queue_at(const mad_command_queue *queue,
                                              uint8_t at);

/**
 * Finds what they write to a register in the end.
 *
 * @param queue The queue.
 * @param handle The card.
 * @param address The register.
 * @param value Where to put it. Left alone if none of them writes it.
 * @return Whether any of them does.
 */
bool mad_queue_find(const mad_command_queue *queue, mad_handle handle,
                    uint8_t address, uint16_t *value);

#ifdef __cplusplus
}
#endif
