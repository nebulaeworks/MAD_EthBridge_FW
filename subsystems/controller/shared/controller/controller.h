/**
 * @file
 * What a controller card sees of the system: the Host registers it reads, the
 * commands it sends, and the events it is told of.
 *
 * It only works on its own data. What it needs to know of the bridge is passed
 * in, and what it finds out is returned.
 */

#pragma once

#include <stdint.h>

#include "base/types.h"
#include "memory/memory.h"
#include "peers/peers.h"
#include "state/store.h"
#include "streams/streams.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a controller has selected, for the Host registers that depend on it.
 */
typedef struct mad_selection {
    /** Whether it has selected a card. */
    bool has_card;

    /** The card. It stays selected if it is removed. */
    mad_handle card;

    /** The card that receives a route. */
    mad_handle route_dest;

    /** The input on that card. */
    uint16_t route_input;

    /** The card that is to send. */
    mad_handle route_source;
} mad_selection;

/**
 * What the controller's parts need to know of the bridge, for one call. The
 * pointers are only valid during that call.
 */
typedef struct mad_controller_world {
    /** The shared state, the one in effect and the one that was asked for. */
    const mad_store *store;

    /** The other bridges. */
    const mad_peers *peers;

    /** The settings that are remembered. */
    const mad_memory *memory;

    /** What the memory needs to look them up. It also has the bridge's ID. */
    mad_memory_world memory_world;

    /** How the inputs are doing. */
    const mad_streams *streams;

    /** What the bridge can do. */
    const mad_bridge_abilities *abilities;

    /** What the Host's VERSION register reads. */
    uint16_t firmware_version;

    /** What the Host's STATUS register reads, see mad_host_status_bit. */
    uint16_t host_status;
} mad_controller_world;

#ifdef __cplusplus
}
#endif
