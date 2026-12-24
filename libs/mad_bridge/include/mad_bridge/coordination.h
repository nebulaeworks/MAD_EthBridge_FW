/**
 * @file
 * What a bridge remembers about coordinators: the one it follows, or its
 * own work if it is one itself. Section 7 of the transport specification
 * has the rules.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/state.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Bridges that can be sent a state at the same time. Any more have to ask
 * again. */
constexpr size_t MAD_REPLIES_MAX = 16;

/**
 * A GET_STATE request that this bridge has made.
 */
typedef struct mad_state_request {
    /** Whether it is still going on. */
    bool active;

    /** The bridge that was asked. */
    mad_bridge_id target;

    /** The REQUEST_ID of the last try. */
    uint16_t id;

    /** How many times it has been sent. */
    uint8_t sent;

    /** When to send it again, or give up. Each part of the reply that arrives
     * puts this off. */
    mad_instant due;
} mad_state_request;

/**
 * A GET_STATE request that this bridge is replying to.
 */
typedef struct mad_state_reply {
    /** Whether there are parts still to send. */
    bool active;

    /** Which request it replies to, and who made it. */
    mad_state_envelope envelope;

    /** The version being sent. */
    mad_state_version version;

    /** The next part to send. */
    uint8_t part;

    /** When to send it. */
    mad_instant due;
} mad_state_reply;

/**
 * What the coordinator has decided about a bridge and its card.
 */
typedef enum mad_place : uint8_t {
    /** Nothing yet, because too little is known about it. */
    MAD_PLACE_UNDECIDED,

    /** It is part of the system. */
    MAD_PLACE_IN,

    /** The system is too large for it. Its card is listed with a fault. */
    MAD_PLACE_TOO_SMALL,

    /** There is no room for it. Its card is not listed. */
    MAD_PLACE_LEFT_OUT
} mad_place;

/**
 * A bridge's work as coordinator. It only matters while the bridge follows
 * itself.
 */
typedef struct mad_coordinator {
    /** Whether there is room for its own card. */
    mad_place own_place;

    /** When it became coordinator, or last took over a state. */
    mad_instant since;

    /** Whether it still has to look for the newest state that any bridge
     * holds. */
    bool adopting;

    /** The last state that lost to another, because only one of them was
     * chosen, or none. It is not fetched again. */
    mad_state_version turned_down;

    /** Whether its next change has to start a new generation. */
    bool new_generation;

    /** When to look again at whether the shared state needs to change. */
    mad_instant review_due;

    /** When its next announcement is due. */
    mad_instant announce_due;

    /** Whether it has announced itself yet. */
    bool has_announced;

    /** Its last announcement. */
    mad_coordinator_message announced;

    /** How many more times to send the newest state to all bridges. */
    uint8_t rounds;

    /** The next part to send. */
    uint8_t part;

    /** When to send it. */
    mad_instant part_due;

    /** When this round of sending it began. */
    mad_instant round_began;
} mad_coordinator;

/**
 * What a bridge remembers about coordinators.
 */
typedef struct mad_coordination {
    /** The coordinator it follows, which can be itself, or none. */
    mad_bridge_id follows;

    /** When it began to follow that one, if it is another bridge. */
    mad_instant follows_since;

    /** When the first bridge's turn to take over begins. Until then, all of
     * them listen for a coordinator. */
    mad_instant turns_from;

    /** The coordinator it lost, or none. */
    mad_bridge_id lost;

    /** When it lost that one. */
    mad_instant lost_at;

    /** Whether it has heard any bridge since then. */
    bool heard_since_loss;

    /** Whether it is cut off from the rest of the system. */
    bool cut_off;

    /** The highest generation number it has heard. */
    uint32_t highest_generation;

    /** When a bridge last appeared that was not there before. */
    mad_instant last_arrival;

    /** The REQUEST_ID to use next. */
    uint16_t next_request_id;

    /** When to ask the coordinator for a state that has been missed, or
     * MAD_NEVER. */
    mad_instant fetch_due;

    /** The state it has asked for. */
    mad_state_request request;

    /** The last state it was sent that is too large for it, or none if it has
     * since held one that is not. */
    mad_state_version unfit;

    /** The states it is sending to those who asked. */
    mad_state_reply replies[MAD_REPLIES_MAX];

    /** Its work as coordinator. */
    mad_coordinator coordinator;
} mad_coordination;

#ifdef __cplusplus
}
#endif
