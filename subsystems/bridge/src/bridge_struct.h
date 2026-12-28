/**
 * @file
 * What a bridge is made of. Only the parts of the bridge see this. Whoever
 * uses the library gets a pointer to it, and no more.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/random.h"
#include "base/types.h"
#include "bridge/action.h"
#include "bridge/bridge.h"
#include "card/card.h"
#include "card_jobs.h"
#include "clock/clock.h"
#include "controller/controller.h"
#include "coordinator/coordinator.h"
#include "election/election.h"
#include "peers/peers.h"
#include "remembered_settings/remembered_settings.h"
#include "requests/requests.h"
#include "state/store.h"
#include "streams/streams.h"
#include "sync/sync.h"
#include "wire/wire.h"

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
 * When a bridge sends its BRIDGE messages, and what the last one said.
 */
typedef struct mad_announcing {
    /** When its next regular BRIDGE message is due. */
    mad_instant regular_due;

    /** When a BRIDGE message about a change is due. */
    mad_instant change_due;

    /** Its last BRIDGE frame, without what may change quietly. */
    uint8_t announced[MAD_BRIDGE_FRAME_SIZE];
} mad_announcing;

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

    /** Which coordinator it follows, and when it takes over. */
    mad_election election;

    /** What it has asked for, and is sending to others. */
    mad_sync sync;

    /** Its work as coordinator. */
    mad_coordinator coordinator;

    /** The commands it has sent and received. */
    mad_requests requests;

    /** What it remembers about the settings of other cards. */
    mad_remembered_settings remembered_settings;

    /** The commands that wait for its own card. */
    mad_card_jobs card_jobs;

    /** What it remembers about its own card if that is a controller. */
    mad_controller controller;

    /** What it has to send and receive, and what it knows about the inputs of
     * every card. */
    mad_streams streams;

    /** What it does to turn the system on. */
    mad_power power;

    /** Whether its network link is up. */
    bool link_up;

    /** When it sends its BRIDGE messages, and what they last said. */
    mad_announcing announcing;

    /** The bridges it has heard since it started. Once the list is full, new
     * ones take the places of those that have gone, or that matter less. */
    mad_peers peers;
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
 * Whether a bridge is too small for the system that it has joined. Its card
 * then has to stay muted, and it does not take over as coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_bridge_is_too_small(const mad_bridge *bridge);

/**
 * Whether a bridge would be too small for the system that it has joined, if it
 * followed no coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it would be.
 */
[[nodiscard]] bool mad_bridge_is_too_small_alone(const mad_bridge *bridge);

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
