/**
 * @file
 * Scheduler: runs events in the order of their simulated times.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include "mad_sim/time.h"

namespace mad::sim {

/**
 * Keeps the simulated time, and the events that are still to come. Time
 * only moves when events run, so a minute of it can pass in far less.
 */
class Scheduler {
  public:
    /** Something that happens at a set time. */
    using Event = std::function<void()>;

    /**
     * The current simulated time.
     *
     * @return The time.
     */
    [[nodiscard]] Time now() const { return now_; }

    /**
     * Schedules an event. Events for the same time run in the order they
     * were scheduled, so that every run is the same.
     *
     * @param time When to run it. A time in the past means now.
     * @param event What to run.
     */
    void at(Time time, Event event);

    /**
     * Schedules an event for some time from now.
     *
     * @param delay How long to wait.
     * @param event What to run.
     */
    void after(Duration delay, Event event);

    /**
     * Runs every event that falls within a length of time, including those
     * scheduled along the way, and moves the time on by that much.
     *
     * @param duration How long to run for.
     */
    void run_for(Duration duration);

    /**
     * How many events are still to come.
     *
     * @return The number of events.
     */
    [[nodiscard]] std::size_t pending() const { return events_.size(); }

  private:
    /** The current simulated time. */
    Time now_{};

    /** Tells events for the same time apart. */
    std::uint64_t next_sequence_{};

    /** The events to come, by time and then by the order they were added. */
    std::map<std::pair<Time, std::uint64_t>, Event> events_;
};

} // namespace mad::sim
