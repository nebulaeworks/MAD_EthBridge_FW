/**
 * @file
 * What a bridge remembers about coordinators: the one it follows, or its
 * own work if it is one itself. Section 7 of the transport specification
 * has the rules.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "state/state.h"
#include "wire/wire.h"
#include "writes/queue.h"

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

    /** One bit for each card in the state, set if the reply holds its
     * settings. That can't change between the parts. */
    uint8_t with_settings[(MAD_CARDS_MAX + 7) / 8];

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

    /** The system is too large for it, or it speaks another version. Its card
     * is listed with a fault. */
    MAD_PLACE_TOO_SMALL,

    /** There is no room for it. Its card is not listed. */
    MAD_PLACE_LEFT_OUT
} mad_place;

/**
 * A bridge's work as coordinator. It only matters while the bridge follows
 * itself.
 */
typedef struct mad_coordinator {
    /** The commands from controllers that write CONTROL or INPUT_ENABLE, in
     * the order in which it accepted them. */
    mad_command_queue queue;

    /** Whether one of them is on its way, as the request of MAD_USER_SETUP. */
    bool sends_queued;

    /** The place of that one in the queue. */
    uint8_t sent_at;

    /** Whether there is room for its own card. */
    mad_place own_place;

    /** Whether its own card has been added to the state, and has not been
     * looked at since. */
    bool own_is_newcomer;

    /** The smallest CAPACITY in the system. */
    uint8_t capacity;

    /** Whether it has been asked to turn the system on. That waits until every
     * bridge has turned its card off. */
    bool power_on_due;

    /** Whether a user has asked for a sample rate since it was last chosen. */
    bool rate_requested;

    /** Whether a rate change is in progress, and the new rate applies. */
    bool rate_applies;

    /** Since when it does. */
    mad_instant rate_since;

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

    /** Whether bridges of another version run the system. */
    bool yields;

    /** The highest generation number it has heard. */
    uint32_t highest_generation;

    /** The number it chose when it started, for the versions of states that it
     * makes as coordinator. */
    uint16_t session;

    /** When a bridge last appeared that was not there before. */
    mad_instant last_arrival;

    /** When to ask the coordinator for a state that has been missed, or
     * MAD_NEVER. */
    mad_instant fetch_due;

    /** The state it has asked for. */
    mad_state_request request;

    /** The last state it was sent that is too large for it, or none if it has
     * since held one that is not. */
    mad_state_version unfit;

    /** Whether a coordinator has replied to it since it started. It has to ask
     * once for the settings of all cards, which STATE messages do not hold. */
    bool has_asked;

    /** How many BRIDGE messages it has sent since it began to follow its
     * coordinator. It stops counting at the largest number. */
    uint8_t introductions;

    /** Whether its coordinator has replied since it listed the bridge's own
     * card, so that any settings for that are now remembered. */
    bool looked_up;

    /** The ID of the card that was looked up. */
    uint16_t looked_up_card;

    /** The states it is sending to those who asked. */
    mad_state_reply replies[MAD_REPLIES_MAX];

    /** Its work as coordinator. */
    mad_coordinator coordinator;
} mad_coordination;

#ifdef __cplusplus
}
#endif
