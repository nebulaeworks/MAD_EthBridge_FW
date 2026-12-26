#include "mad_sim/scheduler.h"

#include <algorithm>

namespace mad::sim {

/**
 *
 */
void Scheduler::at(Time time, Event event) {
    events_.emplace(std::pair{std::max(time, now_), next_sequence_++},
                    std::move(event));
}

/**
 *
 */
void Scheduler::after(Duration delay, Event event) {
    at(now_ + delay, std::move(event));
}

/**
 * @internal
 * Each event is taken out before it runs, because it may schedule others.
 */
void Scheduler::run_for(Duration duration) {
    const Time end = now_ + duration;
    while (!events_.empty() && events_.begin()->first.first <= end) {
        const auto next = events_.extract(events_.begin());
        now_ = next.key().first;
        next.mapped()();
    }
    now_ = end;
}

} // namespace mad::sim
