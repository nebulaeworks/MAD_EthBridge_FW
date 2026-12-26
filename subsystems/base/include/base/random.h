/**
 * @file
 * A small random number generator, used to spread messages out in time. It
 * gives the same numbers on every platform for the same seed, and is not
 * suitable for security.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The generator's state (SplitMix64). Any seed is valid.
 */
typedef struct mad_random {
    /** The seed to start with, then the current state. */
    uint64_t state;
} mad_random;

/**
 * The next random number.
 *
 * @param random The generator to advance.
 * @return A number spread evenly over all 64-bit values.
 */
[[nodiscard]] uint64_t mad_random_next(mad_random *random);

/**
 * The next random number below a limit.
 *
 * @param random The generator to advance.
 * @param limit One more than the largest result. Must not be 0.
 * @return A number from 0 to limit - 1.
 */
[[nodiscard]] uint64_t mad_random_below(mad_random *random, uint64_t limit);

#ifdef __cplusplus
}
#endif
