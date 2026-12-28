/**
 * @file
 * Looking at the data of a state without reading all of it, for the parts of
 * this subsystem.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 * Whether the data of a state says that it is new, without reading the
 * rest.
 *
 * @param data The data of all its parts, joined in order.
 * @param size How many bytes it has.
 * @return Whether the state is new.
 */
[[nodiscard]] bool mad_state_data_is_new(const uint8_t *data, size_t size);
