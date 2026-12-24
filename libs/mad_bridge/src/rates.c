#include "mad_bridge/rates.h"

#include <stddef.h>

#include "mad_bridge/registers.h"

/**
 * What the library knows about one sample rate.
 */
typedef struct known_rate {
    /** The rate, in units of 100 Hz. */
    uint16_t rate;

    /** Its bit in a set of rates. */
    uint16_t bit;

    /** How many samples a base sample holds. */
    uint8_t multiple;
} known_rate;

/** Every sample rate, the highest first. */
static const known_rate KNOWN_RATES[] = {
    {3840, MAD_RATE_384000, 8}, {3528, MAD_RATE_352800, 8},
    {1920, MAD_RATE_192000, 4}, {1764, MAD_RATE_176400, 4},
    {960, MAD_RATE_96000, 2},   {882, MAD_RATE_88200, 2},
    {480, MAD_RATE_48000, 1},   {441, MAD_RATE_44100, 1}};

/** How many there are. */
static constexpr size_t KNOWN_RATE_COUNT =
    sizeof KNOWN_RATES / sizeof KNOWN_RATES[0];

/**
 *
 */
bool mad_rates_include(uint16_t rates, uint16_t rate) {
    for (size_t i = 0; i < KNOWN_RATE_COUNT; ++i) {
        if (KNOWN_RATES[i].rate == rate) {
            return (rates & KNOWN_RATES[i].bit) != 0;
        }
    }
    return false;
}

/**
 *
 */
uint16_t mad_rates_highest(uint16_t rates) {
    for (size_t i = 0; i < KNOWN_RATE_COUNT; ++i) {
        if ((rates & KNOWN_RATES[i].bit) != 0) {
            return KNOWN_RATES[i].rate;
        }
    }
    return 0;
}

/**
 *
 */
uint8_t mad_rate_multiple(uint16_t rate) {
    for (size_t i = 0; i < KNOWN_RATE_COUNT; ++i) {
        if (KNOWN_RATES[i].rate == rate) {
            return KNOWN_RATES[i].multiple;
        }
    }
    return 0;
}
