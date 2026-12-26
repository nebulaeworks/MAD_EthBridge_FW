#include "internal.h"

/**
 *
 */
bool mad_queue_add(mad_bridge *bridge, const mad_command *command) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    if (coordinator->queued == MAD_QUEUE_MAX) {
        return false;
    }
    coordinator->queue[coordinator->queued++] = *command;
    return true;
}

/**
 *
 */
void mad_queue_remove(mad_bridge *bridge, uint8_t at) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    --coordinator->queued;
    for (uint8_t i = at; i < coordinator->queued; ++i) {
        coordinator->queue[i] = coordinator->queue[i + 1];
    }
}

/**
 *
 */
bool mad_queue_find(const mad_bridge *bridge, mad_handle handle,
                    uint8_t address, uint16_t *value) {
    const mad_coordinator *coordinator = &bridge->coordination.coordinator;
    bool is_found = false;
    for (uint8_t i = 0; i < coordinator->queued; ++i) {
        const mad_command *command = &coordinator->queue[i];
        if (command->target.value == handle.value &&
            mad_write_find(command, address, value)) {
            is_found = true;
        }
    }
    return is_found;
}
