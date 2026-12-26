/**
 * @file sync.h
 * @brief Asking other bridges for the shared state, and sending it to those
 * who ask.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/random.h"
#include "base/types.h"
#include "card/action.h"
#include "card/card.h"
#include "choice/choice.h"
#include "commands/commands.h"
#include "memory/memory.h"
#include "peers/peers.h"
#include "state/state.h"
#include "state/store.h"
#include "wire/wire.h"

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

    /** When to send the next part. */
    mad_instant due;
} mad_state_reply;

/**
 * What a bridge has asked for, and what it is sending to others.
 */
typedef struct mad_sync {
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

    /** Whether its coordinator has replied since it listed the bridge's own
     * card, so that any settings for that are now remembered. */
    bool looked_up;

    /** The ID of the card that was looked up. */
    uint16_t looked_up_card;

    /** The states it is sending to those who asked. */
    mad_state_reply replies[MAD_REPLIES_MAX];
} mad_sync;

/**
 * The parts of a bridge that this subsystem works with, which the bridge puts
 * together when it asks. The pointers stay valid for that one call.
 */
typedef struct mad_sync_context {
    /** What has been asked for. */
    mad_sync *sync;

    /** The store, where the states arrive. */
    mad_store *store;

    /** The peers. */
    mad_peers *peers;

    /** What is remembered about cards. */
    mad_memory *memory;

    /** What the bridge has decided about states. */
    mad_choice *choice;

    /** Its commands, which hand out request IDs. */
    mad_commands *commands;

    /** Spreads its messages out in time. */
    mad_random *random;

    /** Its own card. */
    const mad_card *card;

    /** The bridge's own ID. */
    mad_bridge_id own;

    /** The largest system that it can work with, as its CAPACITY says. */
    uint8_t capacity;

    /** The coordinator that it follows, which is itself if it coordinates. */
    mad_bridge_id follows;

    /** Since when it follows that one. */
    mad_instant follows_since;

    /** Whether it acts as coordinator. */
    bool is_coordinator;

    /** Whether the link is up. */
    bool link_up;
} mad_sync_context;

/**
 * How asking a peer for its shared state went. If this bridge is the
 * coordinator, mad_coordinator_adopted() has to be told once it has ended.
 */
typedef enum mad_sync_outcome {
    /** It has not ended just now, or nothing had been asked for. */
    MAD_SYNC_NOT_ENDED,

    /** The state is now held. */
    MAD_SYNC_RECEIVED,

    /** The state did not arrive, or was of no use. */
    MAD_SYNC_FAILED,

    /** The state is too large for this bridge, which must not coordinate the
     * system that it belongs to. */
    MAD_SYNC_TOO_LARGE,
} mad_sync_outcome;

/**
 * How a request ended, and whom it was for.
 */
typedef struct mad_sync_result {
    /** How it went. */
    mad_sync_outcome outcome;

    /** The peer that was asked. */
    mad_bridge_id from;
} mad_sync_result;

/**
 * Asks a peer for its shared state.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param target The peer.
 */
void mad_sync_ask(const mad_sync_context *ctx, mad_instant now,
                  mad_bridge_id target);

/**
 * Forgets the state that has been asked for, but not what other bridges
 * have asked for. Also the way to start.
 *
 * @param ctx The parts of the bridge.
 */
void mad_sync_cancel(const mad_sync_context *ctx);

/**
 * Forgets everything that is going on, because the link went down.
 *
 * @param ctx The parts of the bridge.
 */
void mad_sync_lose_link(const mad_sync_context *ctx);

/**
 * Notes that the bridge has begun to coordinate, so that nothing of what it
 * has asked for or been sent counts any more.
 *
 * @param ctx The parts of the bridge.
 */
void mad_sync_begin_as_coordinator(const mad_sync_context *ctx);

/**
 * Notes that the bridge has begun to follow a coordinator, which has not yet
 * replied about the bridge's own card.
 *
 * @param ctx The parts of the bridge.
 */
void mad_sync_begin_following(const mad_sync_context *ctx);

/**
 * Takes a GET_STATE request, and plans the reply.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that asked.
 * @param request_id Its REQUEST_ID.
 */
void mad_sync_take_request(const mad_sync_context *ctx, mad_instant now,
                           mad_bridge_id source, uint16_t request_id);

/**
 * Takes a reply to this bridge's own GET_STATE request.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that replied.
 * @param header The control header.
 * @param body What follows the header.
 * @return How the request ended, if it did.
 */
[[nodiscard]] mad_sync_result
mad_sync_take_reply(const mad_sync_context *ctx, mad_instant now,
                    mad_bridge_id source, const mad_control_header *header,
                    const uint8_t *body);

/**
 * Takes a STATE message from the coordinator.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that sent it.
 * @param header The control header.
 * @param body What follows the header.
 */
void mad_sync_take_state(const mad_sync_context *ctx, mad_instant now,
                         mad_bridge_id source, const mad_control_header *header,
                         const uint8_t *body);

/**
 * Whether the bridge has to keep what it holds, and so not take what a
 * peer says about its card yet.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_sync_keeps_state(const mad_sync_context *ctx,
                                        mad_instant now);

/**
 * Does what is due: gives up a request, or asks the coordinator for a state
 * that has been missed.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return How a request ended, if it did.
 */
[[nodiscard]] mad_sync_result mad_sync_poll(const mad_sync_context *ctx,
                                            mad_instant now);

/**
 * Writes the next request or part of a reply that is due.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was anything to send.
 */
[[nodiscard]] bool mad_sync_send(const mad_sync_context *ctx, mad_instant now,
                                 mad_action *action);

/**
 * When mad_sync_poll() or mad_sync_send() next has something to do.
 *
 * @param sync What has been asked for.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_sync_next_poll(const mad_sync *sync);

/**
 * Whether a request is going on.
 *
 * @param sync What has been asked for.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_sync_is_asking(const mad_sync *sync);

/**
 * The last state that was too large for the bridge, if it holds none that fits.
 *
 * @param sync What has been asked for.
 * @return Its version, or none.
 */
[[nodiscard]] mad_state_version mad_sync_unfit(const mad_sync *sync);

/**
 * Whether the coordinator has replied since it listed the bridge's own card.
 *
 * @param sync What has been asked for.
 * @param card_id The ID of the bridge's own card.
 * @return Whether it has, for that card.
 */
[[nodiscard]] bool mad_sync_looked_up(const mad_sync *sync, uint16_t card_id);

#ifdef __cplusplus
}
#endif
