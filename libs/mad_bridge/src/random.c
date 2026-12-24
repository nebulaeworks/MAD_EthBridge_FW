#include "mad_bridge/random.h"

/**
 *
 */
uint64_t mad_random_next(mad_random *random) {
    random->state += UINT64_C(0x9E3779B97F4A7C15);
    uint64_t mixed = random->state;
    mixed = (mixed ^ (mixed >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    mixed = (mixed ^ (mixed >> 27)) * UINT64_C(0x94D049BB133111EB);
    return mixed ^ (mixed >> 31);
}

/**
 * @internal
 * The remainder favours low results very slightly. For limits as small as
 * the ones used here, the difference is far too small to matter.
 */
uint64_t mad_random_below(mad_random *random, uint64_t limit) {
    return mad_random_next(random) % limit;
}
