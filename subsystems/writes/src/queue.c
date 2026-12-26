#include "writes/queue.h"

#include "writes/writes.h"

/**
 *
 */
bool mad_queue_add(mad_command_queue *queue, const mad_command *command) {
    if (queue->count == MAD_QUEUE_MAX) {
        return false;
    }
    queue->commands[queue->count++] = *command;
    return true;
}

/**
 *
 */
void mad_queue_remove(mad_command_queue *queue, uint8_t at) {
    --queue->count;
    for (uint8_t i = at; i < queue->count; ++i) {
        queue->commands[i] = queue->commands[i + 1];
    }
}

/**
 *
 */
void mad_queue_clear(mad_command_queue *queue) { queue->count = 0; }

/**
 *
 */
uint8_t mad_queue_count(const mad_command_queue *queue) { return queue->count; }

/**
 *
 */
const mad_command *mad_queue_at(const mad_command_queue *queue, uint8_t at) {
    return &queue->commands[at];
}

/**
 *
 */
bool mad_queue_find(const mad_command_queue *queue, mad_handle handle,
                    uint8_t address, uint16_t *value) {
    bool is_found = false;
    for (uint8_t i = 0; i < queue->count; ++i) {
        const mad_command *command = &queue->commands[i];
        if (command->target.value == handle.value &&
            mad_write_find(command, address, value)) {
            is_found = true;
        }
    }
    return is_found;
}
