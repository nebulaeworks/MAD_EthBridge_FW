/**
 * @file
 * What a bridge is made of. Only the parts of the bridge see this. Whoever
 * uses the library gets a pointer to it, and no more.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/clock.h"
#include "base/random.h"
#include "base/types.h"
#include "bridge/bridge.h"
#include "card/action.h"
#include "card/card.h"
#include "commands/commands.h"
#include "controller.h"
#include "coordination.h"
#include "events.h"
#include "memory.h"
#include "reports.h"
#include "requests.h"
#include "state/store.h"
#include "wire/wire.h"

/** Other bridges that one bridge can keep track of. Any more are ignored
 * until one of them has gone. With the bridge itself, that is one more than
 * it can work with, so that it can tell when there are too many. */
constexpr size_t MAD_PEERS_MAX = MAD_BRIDGES_PER_STEP * MAD_CAPACITY;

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
 * What a bridge does to turn the system on.
 */
typedef struct mad_power {
    /** Whether it has to turn the system on, if that is off. Until then, its
     * card stays on. */
    bool turns_on;

    /** When it may next ask for that. */
    mad_instant ask_due;
} mad_power;

/**
 * One bridge.
 */
struct mad_bridge {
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

    /** The commands it has sent and received. */
    mad_commands commands;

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

    /** What it does to turn the system on. */
    mad_power power;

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
};

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Whether a bridge is the coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_bridge_is_coordinator(const mad_bridge *bridge);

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
