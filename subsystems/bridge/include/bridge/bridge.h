/**
 * @file
 * One bridge. It makes no hardware calls and allocates nothing: the caller
 * provides the memory for the mad_bridge, tells it what happens and when, and
 * carries out the actions it asks for.
 *
 * After any call that takes the time, call mad_bridge_poll() until it
 * returns false, then again when mad_bridge_next_poll() says.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "bridge/action.h"
#include "clock/clock.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * One bridge. What it is made of is private, so that it can change without
 * the code that uses it having to. mad_bridge_size() says how much memory it
 * needs.
 */
typedef struct mad_bridge mad_bridge;

/**
 * What a bridge needs to know before it starts.
 */
typedef struct mad_bridge_config {
    /** Its Ethernet MAC address. */
    mad_bridge_id id;

    /** A random number that differs between bridges and between restarts. */
    uint64_t seed;

    /** What the hardware can do. A capacity of 0, or more than there is
     * memory for, stands for MAD_CAPACITY. */
    mad_bridge_abilities abilities;

    /** The version of the firmware, for controllers to read. */
    uint16_t firmware_version;

    /** Whether it starts because its own power has just been connected, and not
     * for any other reason, such as a crash. It then turns the system on. */
    bool is_power_on;
} mad_bridge_config;

/**
 * How much memory a bridge needs.
 *
 * @return That many bytes.
 */
[[nodiscard]] size_t mad_bridge_size(void);

/**
 * Starts a bridge, with its link down and no card. The memory belongs to the
 * bridge until nothing uses it any more. Starting again in it, or reusing it
 * for anything else, is up to the caller.
 *
 * @param memory Where to keep it: mad_bridge_size() bytes, at an address that
 * suits any type, like one that malloc() returns. That is a multiple of
 * alignof(max_align_t).
 * @param size How many bytes there are.
 * @param now The current time.
 * @param config What it needs to know.
 * @return The bridge, which is at memory, or nullptr if the memory is not
 * suitable.
 */
[[nodiscard]] mad_bridge *mad_bridge_start(void *memory, size_t size,
                                           mad_instant now,
                                           const mad_bridge_config *config);

/**
 * Says whether the network link is up.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param up Whether the link is up.
 */
void mad_bridge_set_link(mad_bridge *bridge, mad_instant now, bool up);

/**
 * Takes the shared time from PTP. Call it whenever the difference from the
 * bridge's own clock changes, and regularly while following a clock master
 * or acting as one.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param shared The shared time at that moment.
 * @param locked Whether the bridge follows a clock master closely enough,
 * or is the clock master itself.
 */
void mad_bridge_set_clock(mad_bridge *bridge, mad_instant now,
                          mad_shared_time shared, bool locked);

/**
 * Says whether a card is plugged in.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param present Whether PRESENT_N is low.
 */
void mad_bridge_set_card_present(mad_bridge *bridge, mad_instant now,
                                 bool present);

/**
 * Says whether the card is asking for attention.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param low Whether INT_N is low.
 */
void mad_bridge_set_card_interrupt(mad_bridge *bridge, mad_instant now,
                                   bool low);

/**
 * Takes the result of a MAD_CARD_ACTION_READ or MAD_CARD_ACTION_WRITE.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param answered Whether the card answered.
 * @param values The registers read, as many as were asked for. Not used
 * after a write, or if the card did not answer.
 */
void mad_bridge_card_done(mad_bridge *bridge, mad_instant now, bool answered,
                          const uint16_t *values);

/**
 * Takes the result of a MAD_ACTION_AUDIO_REPORT.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param report How the inputs of its card have been doing.
 */
void mad_bridge_audio_report(mad_bridge *bridge, mad_instant now,
                             const mad_audio_report *report);

/**
 * Takes a frame that has arrived. Audio frames only show that their sender is
 * there. Their samples are for mad_audio_receive().
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param bytes The Ethernet frame, without its checksum.
 * @param size How many bytes it has.
 */
void mad_bridge_receive(mad_bridge *bridge, mad_instant now,
                        const uint8_t *bytes, size_t size);

/**
 * Finds the next thing to do.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was anything to do.
 */
[[nodiscard]] bool mad_bridge_poll(mad_bridge *bridge, mad_instant now,
                                   mad_action *action);

/**
 * When mad_bridge_poll() next needs to be called, if nothing else happens
 * first.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_bridge_next_poll(const mad_bridge *bridge);

/**
 * What a bridge shows of how it is doing.
 */
typedef struct mad_bridge_view {
    /** Whether it is the coordinator. */
    bool is_coordinator;

    /** Which bridge it takes to be the coordinator: its own ID if it is, or
     * the ID that means none while it has not found one. */
    mad_bridge_id follows;

    /** Whether it is cut off from the system that its controller sees. */
    bool is_cut_off;

    /** Whether its clock is synchronised. */
    bool is_synchronised;

    /** Whether it holds a new state that has not taken effect yet. */
    bool is_state_changing;
} mad_bridge_view;

/**
 * Looks at how a bridge is doing.
 *
 * @param bridge The bridge.
 * @return What it shows.
 */
[[nodiscard]] mad_bridge_view mad_bridge_get_view(const mad_bridge *bridge);

/**
 * Whether the bridge may act as PTP clock master. The caller's PTP then has
 * to take that on, or give it up.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether it may.
 */
[[nodiscard]] bool mad_bridge_may_be_clock_master(const mad_bridge *bridge,
                                                  mad_instant now);

/**
 * Whether a bridge has heard another one recently enough for it to count as
 * there.
 *
 * @param bridge The bridge that did the listening.
 * @param id The bridge to look for.
 * @return Whether it is there.
 */
[[nodiscard]] bool mad_bridge_hears(const mad_bridge *bridge, mad_bridge_id id);

/**
 * Looks up the last BRIDGE message of another bridge.
 *
 * @param bridge The bridge that did the listening.
 * @param id The bridge to look for.
 * @return The message, which is valid until the next call that changes the
 * bridge, or nullptr if the bridge has never been heard.
 */
[[nodiscard]] const mad_bridge_message *
mad_bridge_heard_from(const mad_bridge *bridge, mad_bridge_id id);

#ifdef __cplusplus
}
#endif
