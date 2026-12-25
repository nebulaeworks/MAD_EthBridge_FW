/**
 * @file
 * One bridge. It makes no hardware calls and keeps no hidden state: the
 * caller owns the mad_bridge, tells it what happens and when, and carries
 * out the actions it asks for.
 *
 * After any call that takes the time, call mad_bridge_poll() until it
 * returns false, then again when mad_bridge_next_poll() says.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/action.h"
#include "mad_bridge/card.h"
#include "mad_bridge/clock.h"
#include "mad_bridge/controller.h"
#include "mad_bridge/coordination.h"
#include "mad_bridge/events.h"
#include "mad_bridge/memory.h"
#include "mad_bridge/random.h"
#include "mad_bridge/reports.h"
#include "mad_bridge/requests.h"
#include "mad_bridge/store.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Other bridges that one bridge can keep track of. Any more are ignored
 * until one of them has gone. With the bridge itself, that is one more than
 * it can work with, so that it can tell when there are too many. */
constexpr size_t MAD_PEERS_MAX = MAD_BRIDGES_PER_STEP * MAD_CAPACITY;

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
 * What a bridge knows about another one.
 */
typedef struct mad_peer {
    /** The other bridge. */
    mad_bridge_id id;

    /** Whether it has been heard recently enough to count as there. */
    bool present;

    /** When it was last heard. */
    mad_instant last_heard;

    /** The protocol version it speaks. */
    uint8_t version;

    /** Whether it has sent a BRIDGE message that could be read in full. */
    bool described;

    /** Its last BRIDGE message. If it speaks another version, only the
     * sender is known. */
    mad_bridge_message message;

    /** When it last announced itself as coordinator, or MAD_NEVER. */
    mad_instant announced_at;

    /** Its last announcement as coordinator. */
    mad_coordinator_message announcement;

    /** What this bridge has decided about it, if it is the coordinator. */
    mad_place place;

    /** Whether this bridge, as coordinator, has added its card to the state
     * and has not looked at it since. */
    bool is_newcomer;

    /** Whether this bridge, as coordinator, has worked out which settings to
     * give back to its card, since it came from a state of a lesser kind. What
     * it says after that is not from before. */
    bool is_compared;

    /** When this bridge, as coordinator, may next write to its card. */
    mad_instant write_from;

    /** What its controller is being told about this bridge's card. */
    mad_event_delivery delivery;
} mad_peer;

/**
 * One bridge. Read its fields freely, but change them only through the
 * functions below.
 */
typedef struct mad_bridge {
    /** What it was started with. */
    mad_bridge_config config;

    /** Spreads its messages out in time. */
    mad_random random;

    /** Its own card. */
    mad_card card;

    /** Its view of shared time. */
    mad_clock clock;

    /** Its copy of the shared state. */
    mad_store store;

    /** What it remembers about coordinators. */
    mad_coordination coordination;

    /** What it remembers about the settings of other cards. */
    mad_memory memory;

    /** The commands that wait for its own card. */
    mad_requests requests;

    /** What it remembers about its own card if that is a controller. */
    mad_controller controller;

    /** What that controller has been told. */
    mad_events events;

    /** What it knows about the inputs of every card. */
    mad_reports reports;

    /** What its audio has been told to do. */
    mad_audio_plan plan;

    /** Whether it has to turn the system on, if that is off. Until then, its
     * card stays on. */
    bool turns_on;

    /** When it may next ask for that. */
    mad_instant ask_due;

    /** Whether its network link is up. */
    bool link_up;

    /** When its next regular BRIDGE message is due. */
    mad_instant regular_due;

    /** When a BRIDGE message about a change is due. */
    mad_instant change_due;

    /** Its last BRIDGE frame, without what may change quietly. */
    uint8_t announced[MAD_BRIDGE_FRAME_SIZE];

    /** Entries in use in peers. */
    size_t peer_count;

    /** The bridges it has heard since it started. Once the list is full, new
     * ones take the places of those that have gone, or that matter less. */
    mad_peer peers[MAD_PEERS_MAX];
} mad_bridge;

/**
 * Starts a bridge, with its link down and no card.
 *
 * @param bridge The bridge to set up.
 * @param now The current time.
 * @param config What it needs to know.
 */
void mad_bridge_start(mad_bridge *bridge, mad_instant now,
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
 * Takes the result of a MAD_ACTION_CARD_READ or MAD_ACTION_CARD_WRITE.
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
 * Looks up another bridge.
 *
 * @param bridge The bridge that did the listening.
 * @param id The bridge to look for.
 * @return What is known about it, or nullptr if it has never been heard.
 */
[[nodiscard]] const mad_peer *mad_bridge_find_peer(const mad_bridge *bridge,
                                                   mad_bridge_id id);

/**
 * Whether a bridge is the coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_bridge_is_coordinator(const mad_bridge *bridge);

/**
 * Whether a bridge is too small for the system that it has joined. Its card
 * then has to stay muted, and it does not take over as coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_bridge_is_too_small(const mad_bridge *bridge);

/**
 * The HOST_STATUS register, as this bridge's own controller sees it.
 *
 * @param bridge The bridge.
 * @return The value, see mad_host_status_bit.
 */
[[nodiscard]] uint16_t mad_bridge_host_status(const mad_bridge *bridge);

#ifdef __cplusplus
}
#endif
