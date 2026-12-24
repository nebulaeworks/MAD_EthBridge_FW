/**
 * @file
 * Random: the only source of chance in a simulation.
 */

#pragma once

#include <cstdint>

#include "mad_bridge/random.h"

#include "mad_sim/time.h"

namespace mad::sim {

/**
 * A seeded random source. The standard library's distributions can differ
 * between platforms, so this uses the bridge library's generator, and a
 * seed gives the same run everywhere.
 */
class Random {
  public:
    /**
     * @param seed Decides every number that follows.
     */
    explicit Random(std::uint64_t seed) : state_{seed} {}

    /**
     * Any 64-bit number.
     *
     * @return The number.
     */
    std::uint64_t next() { return mad_random_next(&state_); }

    /**
     * A number below a limit.
     *
     * @param limit One more than the largest result. Must not be 0.
     * @return A number from 0 to limit - 1.
     */
    std::uint64_t below(std::uint64_t limit) {
        return mad_random_below(&state_, limit);
    }

    /**
     * A length of time shorter than a limit.
     *
     * @param limit The limit. Must be more than 0.
     * @return A time from 0 up to the limit.
     */
    Duration below(Duration limit) {
        return Duration(static_cast<Duration::rep>(
            below(static_cast<std::uint64_t>(limit.count()))));
    }

  private:
    /** The generator. */
    mad_random state_;
};

} // namespace mad::sim
