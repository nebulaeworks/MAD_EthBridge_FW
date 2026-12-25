/**
 * @file
 * What a bridge knows about shared time: the difference between PTP time
 * and its own clock, whether it is synchronised, and whether it may act as
 * clock master. Section 4 of the transport specification has the rules.
 *
 * Running PTP itself is up to the hardware, or the simulator.
 */

#pragma once

#include <stdint.h>

#include "mad_bridge/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A bridge's view of shared time.
 */
typedef struct mad_clock {
    /** What to add to the bridge's own time to get shared time. It wraps
     * round if shared time is behind. */
    uint64_t offset;

    /** Whether the bridge is synchronised. */
    bool synchronised;

    /** Whether it has heard another bridge within the last second. */
    bool hearing;

    /** When it last heard another bridge. */
    mad_instant last_heard;

    /** When it last heard a synchronised bridge. Before that, when it began
     * to hear others at all. */
    mad_instant quiet_since;
} mad_clock;

/**
 * Notes that another bridge has been heard.
 *
 * @param clock The clock.
 * @param now The current time.
 * @param synchronised Whether that bridge says it is synchronised.
 */
void mad_clock_hear(mad_clock *clock, mad_instant now, bool synchronised);

/**
 * Notes that the network link has gone down.
 *
 * @param clock The clock.
 */
void mad_clock_lose_link(mad_clock *clock);

/**
 * Takes the shared time from PTP.
 *
 * @param clock The clock.
 * @param now The current time.
 * @param shared The shared time at that moment.
 * @param locked Whether the bridge follows a clock master closely enough,
 * or is the clock master itself.
 * @return Whether shared time has jumped, so that audio clocks that are running
 * cannot be steered to the new time gradually.
 */
bool mad_clock_set(mad_clock *clock, mad_instant now, mad_shared_time shared,
                   bool locked);

/**
 * Notices when no other bridge has been heard for too long.
 *
 * @param clock The clock.
 * @param now The current time.
 */
void mad_clock_poll(mad_clock *clock, mad_instant now);

/**
 * When mad_clock_poll() next has something to do.
 *
 * @param clock The clock.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_clock_next_poll(const mad_clock *clock);

/**
 * The shared time at a moment.
 *
 * @param clock The clock.
 * @param at The moment.
 * @return The shared time.
 */
[[nodiscard]] mad_shared_time mad_clock_shared(const mad_clock *clock,
                                               mad_instant at);

/**
 * Whether the bridge may act as clock master.
 *
 * @param clock The clock.
 * @param now The current time.
 * @return Whether it may.
 */
[[nodiscard]] bool mad_clock_may_be_master(const mad_clock *clock,
                                           mad_instant now);

#ifdef __cplusplus
}
#endif
