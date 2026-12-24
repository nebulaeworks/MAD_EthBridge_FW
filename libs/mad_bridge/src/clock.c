#include "mad_bridge/clock.h"

#include "time_units.h"

/** A bridge that hears no other for this long is not synchronised. */
static constexpr uint64_t SILENCE_LIMIT = 1 * MAD_SECOND;

/** How long a bridge that is not synchronised waits for a synchronised one
 * before it may act as clock master. */
static constexpr uint64_t MASTER_WAIT = 3 * MAD_SECOND;

/**
 *
 */
void mad_clock_hear(mad_clock *clock, mad_instant now, bool synchronised) {
    if (!clock->hearing || synchronised) {
        clock->quiet_since = now;
    }
    clock->hearing = true;
    clock->last_heard = now;
}

/**
 *
 */
void mad_clock_lose_link(mad_clock *clock) {
    clock->hearing = false;
    clock->synchronised = false;
}

/**
 * @internal
 * Losing the clock master does not end synchronisation by itself. The
 * bridge keeps its time until it can follow a new one.
 */
void mad_clock_set(mad_clock *clock, mad_instant now, mad_shared_time shared,
                   bool locked) {
    clock->offset = shared.ns - now.ns;
    if (locked && clock->hearing) {
        clock->synchronised = true;
    }
}

/**
 *
 */
void mad_clock_poll(mad_clock *clock, mad_instant now) {
    if (mad_instant_reached(mad_clock_next_poll(clock), now)) {
        clock->hearing = false;
        clock->synchronised = false;
    }
}

/**
 *
 */
mad_instant mad_clock_next_poll(const mad_clock *clock) {
    const mad_instant never = {MAD_NEVER};
    return clock->hearing ? mad_instant_after(clock->last_heard, SILENCE_LIMIT)
                          : never;
}

/**
 *
 */
mad_shared_time mad_clock_shared(const mad_clock *clock, mad_instant at) {
    const mad_shared_time shared = {at.ns + clock->offset};
    return shared;
}

/**
 *
 */
bool mad_clock_may_be_master(const mad_clock *clock, mad_instant now) {
    return clock->synchronised ||
           (clock->hearing &&
            mad_instant_reached(
                mad_instant_after(clock->quiet_since, MASTER_WAIT), now));
}
