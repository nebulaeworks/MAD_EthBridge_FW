#include "choice.h"

#include <string.h>

#include "base/time_units.h"

/** How long to wait for a reply before asking again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to ask in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

/** How long to wait for the rest of a state after each part of it, or for the
 * first part once the state is known to exist. */
static constexpr uint64_t PARTS_TIMEOUT = 100 * MAD_MS;

/** Time between the parts of a reply. */
static constexpr uint64_t PART_INTERVAL = 1 * MAD_MS;

/** How long a bridge keeps a chosen state after it starts to follow a
 * coordinator whose state is not chosen. That one may want to fetch it. */
static constexpr uint64_t KEEP_CHOSEN = 1 * MAD_SECOND;

/** Messages caused by the same event are spread over this long. */
static constexpr uint64_t EVENT_SPREAD = 10 * MAD_MS;

/**
 * Spreads out the messages that an event causes, so that bridges don't all
 * send at once.
 *
 * @param ctx The parts of the bridge.
 * @param now When the event happened.
 * @return When to send the message.
 */
static mad_instant soon(const mad_sync_context *ctx, mad_instant now) {
    return mad_instant_after(now, mad_random_below(ctx->random, EVENT_SPREAD));
}

/**
 * Puts together what the remembered settings have to know about the bridge.
 *
 * @param ctx The parts of the bridge.
 * @return What it needs.
 */
static mad_remembered_settings_world
remembered_settings_world(const mad_sync_context *ctx) {
    return (mad_remembered_settings_world){
        .own = ctx->own,
        .card = ctx->card,
        .held = mad_store_held(ctx->store),
        .kind = mad_choice_own_kind(ctx->store),
        .is_coordinator = ctx->is_coordinator};
}

/**
 * Until when a bridge refuses any state that is not chosen.
 *
 * @internal
 * If the coordinator's own state is chosen, there is nothing to refuse. The
 * chosen state may then be the one that the coordinator has just sent.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return That time, or now if it refuses none.
 */
static mad_instant keeps_until(const mad_sync_context *ctx, mad_instant now) {
    const mad_instant end = mad_instant_after(ctx->follows_since, KEEP_CHOSEN);
    const mad_peer *coordinator = mad_peers_get(ctx->peers, ctx->follows);
    const bool keeps = mad_store_held(ctx->store)->is_chosen &&
                       coordinator != nullptr &&
                       !coordinator->announcement.sender.state_is_chosen &&
                       !mad_instant_reached(end, now);
    return keeps ? end : now;
}

/**
 * Whether a state from the coordinator that a bridge follows would replace
 * the one it holds.
 *
 * @param ctx The parts of the bridge.
 * @param version The version of that state.
 * @return Whether it would.
 */
static bool is_wanted(const mad_sync_context *ctx, mad_state_version version) {
    const mad_state_version held = mad_store_held(ctx->store)->version;
    return mad_same_bridge(version.coordinator, ctx->follows) &&
           (!mad_same_bridge(held.coordinator, version.coordinator) ||
            mad_state_version_newer(version, held));
}

/**
 * Whether a state is worth asking for. One that was too large is not, but if
 * its version arrives again by itself, it may be a different state from a
 * coordinator that has restarted.
 *
 * @param ctx The parts of the bridge.
 * @param version The version of that state.
 * @return Whether it is.
 */
static bool is_worth_asking_for(const mad_sync_context *ctx,
                                mad_state_version version) {
    return is_wanted(ctx, version) &&
           !mad_state_version_equal(version, ctx->sync->unfit);
}

/**
 * Whether a bridge refuses its coordinator's state, because that is new and
 * its own is established.
 *
 * @param ctx The parts of the bridge.
 * @param coordinator The coordinator that it follows.
 * @return Whether it does.
 */
static bool refuses_state(const mad_sync_context *ctx,
                          const mad_peer *coordinator) {
    return coordinator->announcement.sender.state_is_new &&
           mad_store_is_established(ctx->store);
}

/**
 * Whether a bridge has to ask for card settings: once after it has started,
 * and again if they turn out to be lost for its own card, once that is listed.
 *
 * @param ctx The parts of the bridge.
 * @return Whether it does.
 */
static bool misses_settings(const mad_sync_context *ctx) {
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(ctx->store), ctx->own);
    return !ctx->sync->has_asked ||
           (mad_card_needs_settings(ctx->card) && entry != nullptr &&
            entry->card.id == ctx->card->identity.id);
}

/**
 * Whether a bridge should ask its coordinator for the state, because it knows
 * of one that it does not have, or for the settings that come with it.
 *
 * @param ctx The parts of the bridge.
 * @return Whether it should.
 */
static bool has_to_ask(const mad_sync_context *ctx) {
    const mad_peer *coordinator = mad_peers_get(ctx->peers, ctx->follows);
    if (coordinator == nullptr ||
        mad_choice_introduces_itself(&ctx->sync->choice, ctx->store, ctx->peers,
                                     ctx->follows)) {
        return false;
    }
    const mad_assembly *assembly = &ctx->store->assembly;
    if (assembly->active && is_worth_asking_for(ctx, assembly->version)) {
        return true;
    }
    const mad_state_version announced = coordinator->announcement.held;
    if (mad_state_version_is_none(announced) ||
        refuses_state(ctx, coordinator) ||
        mad_state_version_equal(announced, ctx->sync->unfit)) {
        return false;
    }
    return is_wanted(ctx, announced) || misses_settings(ctx);
}

/**
 * Whether a bridge has room for the state that a part belongs to. If not, it
 * remembers that, so that it does not ask for the same state again.
 *
 * @param ctx The parts of the bridge.
 * @param part The part.
 * @return Whether it has, as far as the part shows.
 */
static bool has_room(const mad_sync_context *ctx, const mad_state_part *part) {
    if (mad_state_part_fits(part, ctx->capacity)) {
        return true;
    }
    ctx->sync->unfit = part->version;
    return false;
}

/**
 * Whether a bridge has to keep its own state, rather than the one whose parts
 * have all arrived.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return Whether it does.
 */
static bool keeps_own(const mad_sync_context *ctx, mad_instant now) {
    const mad_assembly *arrived = &ctx->store->assembly;
    if (!ctx->is_coordinator) {
        return keeps_until(ctx, now).ns != now.ns &&
               !mad_state_data_is_chosen(arrived->bytes, arrived->size);
    }
    const bool takes_over = mad_choice_takes_over(ctx->store, ctx->peers);
    mad_choice_turn_down(&ctx->sync->choice,
                         takes_over ? mad_store_held(ctx->store)->version
                                    : arrived->version);
    return !takes_over;
}

/**
 * Whether a coordinator has asked for a state that it can do without: a
 * chosen one, when its own is established but not chosen.
 *
 * @param ctx The parts of the bridge.
 * @return Whether it has.
 */
static bool can_do_without(const mad_sync_context *ctx) {
    const mad_peer *peer = mad_peers_get(ctx->peers, ctx->sync->request.target);
    return ctx->is_coordinator && peer != nullptr &&
           peer->message.sender.state_is_chosen &&
           mad_store_is_established(ctx->store) &&
           !mad_store_held(ctx->store)->is_chosen;
}

/**
 * Holds the state whose parts have all arrived, unless the bridge has to keep
 * its own.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return Whether the state is now held.
 */
static bool hold(const mad_sync_context *ctx, mad_instant now) {
    const mad_state_version none = {};
    if (keeps_own(ctx, now)) {
        mad_store_abandon(ctx->store);
        return false;
    }
    if (!mad_store_finish(ctx->store)) {
        return false;
    }
    ctx->sync->unfit = none;
    return true;
}

/**
 * Whether a version is the one that a bridge already holds.
 *
 * @param ctx The parts of the bridge.
 * @param version The version.
 * @return Whether it is.
 */
static bool is_held(const mad_sync_context *ctx, mad_state_version version) {
    return mad_state_version_equal(version,
                                   mad_store_held(ctx->store)->version);
}

/**
 * Takes a reply whose parts have all arrived: the state, unless the bridge
 * already holds it, and the settings that came with it.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @return Whether the state is now held.
 */
static bool take_whole_reply(const mad_sync_context *ctx, mad_instant now) {
    const bool follows = !ctx->is_coordinator;
    const mad_state_version none = {};
    const bool had_state = !is_held(ctx, none);
    const mad_state_kind before = mad_choice_own_kind(ctx->store);
    if (!(follows && is_held(ctx, ctx->store->assembly.version)) &&
        !hold(ctx, now)) {
        return false;
    }
    const mad_remembered_settings_world world = remembered_settings_world(ctx);
    mad_remembered_settings_take_reply(
        ctx->remembered_settings, &world, ctx->peers, &ctx->store->assembly,
        !follows && had_state && world.kind > before);
    if (follows) {
        mad_sync *sync = ctx->sync;
        const mad_state_card *entry =
            mad_state_find_card(mad_store_held(ctx->store), ctx->own);
        sync->has_asked = true;
        sync->looked_up = entry != nullptr;
        sync->looked_up_card = entry != nullptr ? entry->card.id : 0;
    }
    return true;
}

/**
 * Prepares the card settings that go with one part of a reply. Which cards they
 * are for is decided before the first part.
 *
 * @param ctx The parts of the bridge.
 * @param reply The reply.
 * @param list Where to put the settings.
 * @return Whether they are all still known. If not, the reply can't go on.
 */
static bool list_settings(const mad_sync_context *ctx, mad_state_reply *reply,
                          mad_settings_list *list) {
    const mad_remembered_settings_world world = remembered_settings_world(ctx);
    mad_remembered_settings_collect(ctx->remembered_settings, &world, list);
    if (reply->part == 0) {
        memset(reply->with_settings, 0, sizeof reply->with_settings);
    }
    const size_t count = mad_store_held(ctx->store)->card_count;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *bits = &reply->with_settings[i / 8];
        const uint8_t bit = (uint8_t)(1U << (i % 8));
        if (reply->part == 0 && list->of_card[i] != nullptr) {
            *bits |= bit;
        }
        if ((*bits & bit) == 0) {
            list->of_card[i] = nullptr;
        } else if (list->of_card[i] == nullptr) {
            return false;
        }
    }
    return true;
}

/**
 * Writes the next part of a reply.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param reply The reply, which has parts left to send.
 * @param frame Where to put it.
 * @return Whether there was anything to send.
 */
static bool send_reply(const mad_sync_context *ctx, mad_instant now,
                       mad_state_reply *reply, mad_frame *frame) {
    const mad_state *held = mad_store_held(ctx->store);
    if (mad_state_version_is_none(held->version)) {
        frame->size = mad_write_no_state_frame(&reply->envelope, frame->bytes);
        reply->active = false;
        return true;
    }
    if (!mad_state_version_equal(reply->version, held->version)) {
        reply->version = held->version;
        reply->part = 0;
    }
    mad_settings_list settings;
    if (!list_settings(ctx, reply, &settings)) {
        reply->active = false;
        return false;
    }
    frame->size = mad_write_state_frame(held, &settings, reply->part,
                                        &reply->envelope, frame->bytes);
    reply->due = mad_instant_after(now, PART_INTERVAL);
    reply->active = ++reply->part < mad_state_part_count(held, &settings);
    return true;
}

/**
 * Ends a request.
 *
 * @param ctx The parts of the bridge.
 * @param outcome How it went.
 * @return The same, with the peer that was asked.
 */
static mad_sync_result end(const mad_sync_context *ctx,
                           mad_sync_outcome outcome) {
    const mad_sync_result result = {outcome, ctx->sync->request.target};
    mad_sync_cancel(ctx);
    return result;
}

/**
 * Ends a request, if the state arrived or not.
 *
 * @param ctx The parts of the bridge.
 * @param received Whether the state is now held.
 * @return How it ended.
 */
static mad_sync_result finish(const mad_sync_context *ctx, bool received) {
    return end(ctx, received ? MAD_SYNC_RECEIVED : MAD_SYNC_FAILED);
}

/**
 * Says that nothing has ended.
 *
 * @return That.
 */
static mad_sync_result ongoing(void) {
    return (mad_sync_result){.outcome = MAD_SYNC_NOT_ENDED};
}

/**
 * Asks a peer for its shared state.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param target The peer.
 */
static void ask(const mad_sync_context *ctx, mad_instant now,
                mad_bridge_id target) {
    mad_sync_cancel(ctx);
    mad_state_request *request = &ctx->sync->request;
    request->active = true;
    request->target = target;
    request->sent = 0;
    request->due = now;
}

/**
 *
 */
void mad_sync_cancel(const mad_sync_context *ctx) {
    ctx->sync->request.active = false;
    ctx->sync->fetch_due.ns = MAD_NEVER;
    mad_store_abandon(ctx->store);
}

/**
 *
 */
void mad_sync_lose_link(const mad_sync_context *ctx) {
    mad_sync_cancel(ctx);
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        ctx->sync->replies[i].active = false;
    }
}

/**
 *
 */
void mad_sync_begin_as_coordinator(const mad_sync_context *ctx) {
    const mad_state_version none = {};
    mad_sync_cancel(ctx);
    ctx->sync->unfit = none;
    mad_choice_begin_coordinating(&ctx->sync->choice);
}

/**
 *
 */
void mad_sync_begin_following(const mad_sync_context *ctx) {
    mad_sync_cancel(ctx);
    ctx->sync->looked_up = false;
    mad_choice_begin_following(&ctx->sync->choice);
}

/**
 * Takes a GET_STATE request, and plans the reply.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that asked.
 * @param request_id Its REQUEST_ID.
 */
static void take_request(const mad_sync_context *ctx, mad_instant now,
                         mad_bridge_id source, uint16_t request_id) {
    // A repeated request replaces the first, so that each bridge is sent one
    // reply at a time.
    mad_state_reply *slot = nullptr;
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        mad_state_reply *reply = &ctx->sync->replies[i];
        if (reply->active && mad_same_bridge(reply->envelope.to, source)) {
            slot = reply;
            break;
        }
        if (!reply->active && slot == nullptr) {
            slot = reply;
        }
    }
    if (slot == nullptr) {
        return;
    }
    slot->active = true;
    slot->envelope.from = ctx->own;
    slot->envelope.to = source;
    slot->envelope.request_id = request_id;
    slot->version = mad_store_held(ctx->store)->version;
    slot->part = 0;
    slot->due = now;
}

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
static mad_sync_result take_reply(const mad_sync_context *ctx, mad_instant now,
                                  mad_bridge_id source,
                                  const mad_control_header *header,
                                  const uint8_t *body) {
    mad_state_request *request = &ctx->sync->request;
    if (!request->active || !mad_same_bridge(source, request->target) ||
        header->request_id != request->id) {
        return ongoing();
    }
    mad_state_part part;
    if (header->result != MAD_RESULT_SUCCESS) {
        return finish(ctx, false);
    }
    if (!mad_read_state_part(body, header->length, &part)) {
        return ongoing();
    }
    if (!ctx->is_coordinator && !is_wanted(ctx, part.version) &&
        !is_held(ctx, part.version)) {
        return finish(ctx, false);
    }
    if (!has_room(ctx, &part)) {
        if (can_do_without(ctx)) {
            const mad_state_version none = {};
            ctx->sync->unfit = none;
            mad_choice_turn_down(&ctx->sync->choice, part.version);
            return finish(ctx, false);
        }
        return end(ctx, MAD_SYNC_TOO_LARGE);
    }
    request->due = mad_instant_after(now, PARTS_TIMEOUT);
    if (!mad_store_take_part(ctx->store, &part, header->request_id)) {
        return ongoing();
    }
    return finish(ctx, take_whole_reply(ctx, now));
}

/**
 *
 */
bool mad_sync_keeps_state(const mad_sync_context *ctx, mad_instant now) {
    const mad_peer *coordinator = mad_peers_get(ctx->peers, ctx->follows);
    return keeps_until(ctx, now).ns != now.ns ||
           (coordinator != nullptr && refuses_state(ctx, coordinator));
}

/**
 * Takes a STATE message from the coordinator.
 *
 * @internal
 * While a reply is arriving, STATE messages are left alone. Only one state
 * can be put together at a time, and mixing the two would finish neither.
 *
 * @param ctx The parts of the bridge.
 * @param now The current time.
 * @param source The bridge that sent it.
 * @param header The control header.
 * @param body What follows the header.
 */
static void take_state(const mad_sync_context *ctx, mad_instant now,
                       mad_bridge_id source, const mad_control_header *header,
                       const uint8_t *body) {
    mad_state_part part;
    if (ctx->is_coordinator || ctx->sync->request.active ||
        !mad_same_bridge(source, ctx->follows) ||
        mad_choice_introduces_itself(&ctx->sync->choice, ctx->store, ctx->peers,
                                     ctx->follows) ||
        !mad_read_state_part(body, header->length, &part) ||
        !is_wanted(ctx, part.version)) {
        return;
    }
    // If parts are still missing, the next poll starts the wait again.
    ctx->sync->fetch_due.ns = MAD_NEVER;
    if (!has_room(ctx, &part)) {
        mad_store_abandon(ctx->store);
    } else if (mad_store_take_part(ctx->store, &part, 0)) {
        hold(ctx, now);
    }
}

/**
 *
 */
mad_sync_result mad_sync_poll(const mad_sync_context *ctx, mad_instant now) {
    mad_sync *sync = ctx->sync;
    const mad_state_request *request = &sync->request;
    if (request->active) {
        const bool given_up =
            mad_instant_reached(request->due, now) && request->sent == TRIES;
        return given_up ? finish(ctx, false) : ongoing();
    }
    if (ctx->is_coordinator || !ctx->link_up || !has_to_ask(ctx)) {
        sync->fetch_due.ns = MAD_NEVER;
    } else if (sync->fetch_due.ns == MAD_NEVER) {
        const mad_instant from = keeps_until(ctx, now);
        sync->fetch_due = mad_instant_after(soon(ctx, from), PARTS_TIMEOUT);
    } else if (mad_instant_reached(sync->fetch_due, now)) {
        ask(ctx, now, ctx->follows);
    }
    return ongoing();
}

/**
 *
 */
bool mad_sync_send(const mad_sync_context *ctx, mad_instant now,
                   mad_frame *frame) {
    mad_sync *sync = ctx->sync;
    mad_state_request *request = &sync->request;
    if (request->active && mad_instant_reached(request->due, now)) {
        request->id = mad_requests_next_id(ctx->requests);
        request->due = mad_instant_after(now, REPLY_TIMEOUT);
        ++request->sent;
        frame->size = mad_write_get_state_frame(ctx->own, request->target,
                                                request->id, frame->bytes);
        return true;
    }

    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        mad_state_reply *reply = &sync->replies[i];
        if (reply->active && mad_instant_reached(reply->due, now) &&
            send_reply(ctx, now, reply, frame)) {
            return true;
        }
    }
    return false;
}

/**
 *
 */
mad_instant mad_sync_next_poll(const mad_sync *sync) {
    mad_instant next = sync->fetch_due;
    if (sync->request.active) {
        next = mad_instant_earlier(next, sync->request.due);
    }
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        if (sync->replies[i].active) {
            next = mad_instant_earlier(next, sync->replies[i].due);
        }
    }
    return next;
}

/**
 *
 */
mad_sync_status mad_sync_get_status(const mad_sync *sync,
                                    const mad_store *store) {
    return (mad_sync_status){.is_asking = sync->request.active,
                             .is_adopting = sync->choice.adopting,
                             .unfit = sync->unfit,
                             .kind = mad_choice_own_kind(store),
                             .has_looked_up = sync->looked_up,
                             .looked_up_card = sync->looked_up_card};
}

/**
 *
 */
bool mad_sync_introduces_itself(const mad_sync *sync, const mad_store *store,
                                const mad_peers *peers, mad_bridge_id follows) {
    return mad_choice_introduces_itself(&sync->choice, store, peers, follows);
}

/**
 *
 */
void mad_sync_introduced(mad_sync *sync) {
    mad_choice_introduced(&sync->choice);
}

/**
 * @internal
 * A coordinator only asks for a state if that is the only way to learn which
 * one is better. If it finds none, it is done looking.
 */
bool mad_sync_review(const mad_sync_context *ctx, mad_instant now) {
    const mad_peer *holder = mad_choice_find_state(
        &ctx->sync->choice, ctx->store, ctx->peers, ctx->own, ctx->link_up);
    if (holder == nullptr) {
        mad_choice_stop_adopting(&ctx->sync->choice);
        return false;
    }
    ask(ctx, now, holder->id);
    return true;
}

/**
 * @internal
 * The defaults that the remembered settings hold are matched to the state
 * before a request is answered, so that what is sent is up to date.
 */
mad_sync_result mad_sync_take(const mad_sync_context *ctx, mad_instant now,
                              mad_bridge_id source,
                              const mad_control_header *header,
                              const uint8_t *body) {
    const bool request = header->type == MAD_FRAME_REQUEST;
    if (request && header->message == MAD_MESSAGE_STATE) {
        take_state(ctx, now, source, header, body);
    } else if (header->message != MAD_MESSAGE_GET_STATE) {
        return ongoing();
    } else if (header->type == MAD_FRAME_REPLY) {
        return take_reply(ctx, now, source, header, body);
    } else if (request && header->length == 0) {
        mad_remembered_settings_match_defaults(ctx->remembered_settings,
                                               mad_store_held(ctx->store));
        take_request(ctx, now, source, header->request_id);
    }
    return ongoing();
}
