/**
 * @file
 * The small value types the whole library shares. Each is its own struct,
 * because C would let plain integers of different meanings be mixed up
 * without a warning.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Bytes in a bridge ID. */
constexpr size_t MAD_BRIDGE_ID_SIZE = 6;

/**
 * A bridge ID, which is the bridge's Ethernet MAC address. All zeros means
 * no bridge.
 */
typedef struct mad_bridge_id {
    /** The address, in the order it is sent. */
    uint8_t bytes[MAD_BRIDGE_ID_SIZE];
} mad_bridge_id;

/**
 * Orders two bridge IDs. The lower one has priority wherever the
 * specification compares them.
 *
 * @param a The first ID.
 * @param b The second ID.
 * @return Negative if a is lower, positive if b is, 0 if they are equal.
 */
[[nodiscard]] int mad_bridge_id_compare(mad_bridge_id a, mad_bridge_id b);

/**
 * Whether an ID is the all-zero one that means no bridge.
 *
 * @param id The ID to check.
 * @return Whether it names no bridge.
 */
[[nodiscard]] bool mad_bridge_id_is_none(mad_bridge_id id);

/**
 * A moment on this bridge's own clock, which never jumps or goes back. It
 * means nothing to other bridges, unlike PTP time.
 */
typedef struct mad_instant {
    /** Nanoseconds since any fixed moment. */
    uint64_t ns;
} mad_instant;

/** An instant that never comes. */
constexpr uint64_t MAD_NEVER = UINT64_MAX;

/**
 * The instant a given time after another.
 *
 * @param from Where to count from.
 * @param ns How much later, in nanoseconds.
 * @return The later instant.
 */
[[nodiscard]] mad_instant mad_instant_after(mad_instant from, uint64_t ns);

/**
 * Whether an instant has come. MAD_NEVER never has.
 *
 * @param due The instant to check.
 * @param now The current time.
 * @return Whether due is now or earlier.
 */
[[nodiscard]] bool mad_instant_reached(mad_instant due, mad_instant now);

/**
 * The earlier of two instants.
 *
 * @param a The first instant.
 * @param b The second instant.
 * @return Whichever comes first.
 */
[[nodiscard]] mad_instant mad_instant_earlier(mad_instant a, mad_instant b);

/**
 * A moment in PTP time, which all synchronised bridges share. It can jump
 * when a bridge starts following a different clock master.
 */
typedef struct mad_shared_time {
    /** Nanoseconds of PTP time. */
    uint64_t ns;
} mad_shared_time;

/**
 * The number that stands for a card, whichever bridge it is on. 0 means no
 * card.
 */
typedef struct mad_handle {
    /** The number, as registers and messages hold it. */
    uint16_t value;
} mad_handle;

/** The handle that stands for the Host, so no card can have it. */
constexpr uint16_t MAD_HOST_HANDLE = 0x0008;

#ifdef __cplusplus
}
#endif
