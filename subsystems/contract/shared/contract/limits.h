/**
 * @file
 * Numbers that the card contract fixes, and that more than one part relies on.
 */

#pragma once

#include <stdint.h>

#include "base/time_units.h"

/** The largest frame size, in base samples. */
constexpr uint8_t MAD_LARGEST_SIZE = 6;

/** Sample rates are in units of 100 Hz, so this many microseconds at a rate of
 * 1 make one sample. */
constexpr uint64_t MAD_SAMPLE_US = 10'000;

/** How long a card may take to lock to its clocks. */
constexpr uint64_t MAD_LOCK_LIMIT = 500 * MAD_MS;
