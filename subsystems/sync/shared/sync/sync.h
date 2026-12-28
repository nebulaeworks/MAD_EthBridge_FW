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
#include "card/card.h"
#include "peers/peers.h"
#include "remembered_settings/remembered_settings.h"
#include "requests/requests.h"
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
 * What a bridge has decided about the states that it has seen.
 */
typedef struct mad_choice {
    /** How many BRIDGE messages it has sent to its new coordinator, to say what
     * it holds before it takes a better state. */
    uint8_t introductions;

    /** Whether it is a coordinator that is still looking for a better state
     * than its own. */
    bool adopting;

    /** The version of a state that it did not take, which is not worth asking
     * for again. */
    mad_state_version turned_down;
} mad_choice;

/**
 * What a bridge has asked for, what it is sending to others, and which state
 * it holds.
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

    /** What it has decided about the states that it has seen. */
    mad_choice choice;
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
    const mad_peers *peers;

    /** What is remembered about cards. */
    mad_remembered_settings *remembered_settings;

    /** Its commands, which hand out request IDs. */
    mad_requests *requests;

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
 * What the rest of the bridge may ask about the exchange of states.
 */
typedef struct mad_sync_status {
    /** Whether a request for a state is going on. */
    bool is_asking;

    /** Whether the coordinator is still looking for a better state than its
     * own. */
    bool is_adopting;

    /** The last state that was too large for the bridge, or none if it holds
     * one that fits. */
    mad_state_version unfit;

    /** What kind of state the bridge holds itself. */
    mad_state_kind kind;

    /** Whether the coordinator has replied since it listed the bridge's own
     * card. */
    bool has_looked_up;

    /** The ID of the card that was looked up. */
    uint16_t looked_up_card;
} mad_sync_status;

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
 * has asked for or been sent counts any more, and so that it looks for a
 * better state than its own.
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
 * Takes a STATE, GET_STATE request or GET_STATE reply message, and passes over
 * any other.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that sent it.
 * @param header The control header.
 * @param body What follows the header.
 * @return How the bridge's own request ended, if it did.
 */
[[nodiscard]] mad_sync_result mad_sync_take(const mad_sync_context *ctx,
                                            mad_instant now,
                                            mad_bridge_id source,
                                            const mad_control_header *header,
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
 * Asks the peer whose state the coordinator has to fetch, if there is one.
 * Otherwise the coordinator has found no better state than its own.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return Whether it asked.
 */
[[nodiscard]] bool mad_sync_review(const mad_sync_context *ctx,
                                   mad_instant now);

/**
 * Writes the next request or part of a reply that is due.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param frame Where to put it.
 * @return Whether there was anything to send.
 */
[[nodiscard]] bool mad_sync_send(const mad_sync_context *ctx, mad_instant now,
                                 mad_frame *frame);

/**
 * When mad_sync_poll() or mad_sync_send() next has something to do.
 *
 * @param sync What has been asked for.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_sync_next_poll(const mad_sync *sync);

/**
 * What the rest of the bridge may ask about the exchange of states.
 *
 * @param sync What has been asked for.
 * @param store The bridge's store.
 * @return The status.
 */
[[nodiscard]] mad_sync_status mad_sync_get_status(const mad_sync *sync,
                                                  const mad_store *store);

/**
 * Whether a bridge first has to tell its new coordinator what it holds, before
 * it takes that one's state, because that is of a better kind. The coordinator
 * may have to give back settings to its card.
 *
 * @param sync What has been asked for.
 * @param store The bridge's store.
 * @param peers The peers.
 * @param follows The coordinator that it follows.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_sync_introduces_itself(const mad_sync *sync,
                                              const mad_store *store,
                                              const mad_peers *peers,
                                              mad_bridge_id follows);

/**
 * Notes that a BRIDGE message has been sent to the new coordinator.
 *
 * @param sync What has been asked for.
 */
void mad_sync_introduced(mad_sync *sync);
#ifdef __cplusplus
}
#endif
