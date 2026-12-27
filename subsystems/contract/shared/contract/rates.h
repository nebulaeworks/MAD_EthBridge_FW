/**
 * @file
 * Sample rates. A single one is a number in units of 100 Hz, and a set of them
 * has the format of the RATES register, see mad_rate_bit.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Whether a set of rates includes one of them.
 *
 * @param rates The set.
 * @param rate The rate, in units of 100 Hz.
 * @return Whether it does. No set includes 0, or a rate that MAD does not
 * have.
 */
[[nodiscard]] bool mad_rates_include(uint16_t rates, uint16_t rate);

/**
 * The highest of a set of rates.
 *
 * @param rates The set.
 * @return The rate in units of 100 Hz, or 0 if the set is empty.
 */
[[nodiscard]] uint16_t mad_rates_highest(uint16_t rates);

/**
 * How many samples a base sample holds.
 *
 * @param rate The sample rate, in units of 100 Hz.
 * @return 1, 2, 4 or 8, or 0 if MAD does not have that rate.
 */
[[nodiscard]] uint8_t mad_rate_multiple(uint16_t rate);

#ifdef __cplusplus
}
#endif
