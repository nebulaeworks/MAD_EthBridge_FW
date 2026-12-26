/**
 * @file
 * Simulated time.
 */

#pragma once

#include <chrono>

namespace mad::sim {

/** A length of simulated time. */
using Duration = std::chrono::nanoseconds;

/**
 * The clock that simulated time belongs to. Having its own type keeps
 * simulated times from being mixed up with the computer's.
 */
struct SimClock {
    /** A length of time on this clock. */
    using duration = Duration;

    /** The number type that counts it. */
    using rep = duration::rep;

    /** The unit it is counted in. */
    using period = duration::period;

    /** A moment on this clock. */
    using time_point = std::chrono::time_point<SimClock>;

    /** The clock never goes back. */
    static constexpr bool is_steady = true;
};

/** A moment in simulated time, counted from the start of the simulation. */
using Time = SimClock::time_point;

} // namespace mad::sim
