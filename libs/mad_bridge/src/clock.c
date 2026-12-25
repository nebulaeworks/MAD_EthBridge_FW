#include "mad_bridge/clock.h"

#include "time_units.h"

/** A bridge that hears no other for this long is not synchronised. */
static constexpr uint64_t SILENCE_LIMIT = 1 * MAD_SECOND;

/** How long a bridge that is not synchronised waits for a synchronised one
 * before it may act as clock master. */
static constexpr uint64_t MASTER_WAIT = 3 * MAD_SECOND;

/** The largest change in shared time that audio clocks are steered through. The
 * card contract leaves some 50 parts per million for that, so it takes 2 s. */
static constexpr uint64_t JUMP_LIMIT = MAD_MS / 10;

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
bool mad_clock_set(mad_clock *clock, mad_instant now, mad_shared_time shared,
                   bool locked) {
    const uint64_t offset = shared.ns - now.ns;
    const uint64_t ahead = offset - clock->offset;
    const uint64_t behind = clock->offset - offset;
    clock->offset = offset;
    if (locked && clock->hearing) {
        clock->synchronised = true;
    }
    return ahead > JUMP_LIMIT && behind > JUMP_LIMIT;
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
