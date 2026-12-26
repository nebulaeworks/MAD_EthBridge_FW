#include <string.h>

#include "base/time_units.h"
#include "internal.h"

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

/**
 * Until when a bridge refuses any state that is not chosen.
 *
 * @internal
 * If the coordinator's own state is chosen, there is nothing to refuse. The
 * chosen state may then be the one that the coordinator has just sent.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return That time, or now if it refuses none.
 */
static mad_instant keeps_until(const mad_bridge *bridge, mad_instant now) {
    const mad_instant end =
        mad_instant_after(bridge->coordination.follows_since, KEEP_CHOSEN);
    const mad_peer *coordinator =
        mad_peers_get(&bridge->peers, bridge->coordination.follows);
    const bool keeps = mad_store_held(&bridge->store)->is_chosen &&
                       coordinator != nullptr &&
                       !coordinator->announcement.sender.state_is_chosen &&
                       !mad_instant_reached(end, now);
    return keeps ? end : now;
}

/**
 * Whether a state from the coordinator that a bridge follows would replace
 * the one it holds.
 *
 * @param bridge The bridge.
 * @param version The version of that state.
 * @return Whether it would.
 */
static bool is_wanted(const mad_bridge *bridge, mad_state_version version) {
    const mad_state_version held = mad_store_held(&bridge->store)->version;
    return mad_same_bridge(version.coordinator, bridge->coordination.follows) &&
           (!mad_same_bridge(held.coordinator, version.coordinator) ||
            mad_state_version_newer(version, held));
}

/**
 * Whether a state is worth asking for. One that was too large is not, but if
 * its version arrives again by itself, it may be a different state from a
 * coordinator that has restarted.
 *
 * @param bridge The bridge.
 * @param version The version of that state.
 * @return Whether it is.
 */
static bool is_worth_asking_for(const mad_bridge *bridge,
                                mad_state_version version) {
    return is_wanted(bridge, version) &&
           !mad_state_version_equal(version, bridge->coordination.unfit);
}

/**
 * Whether a bridge refuses its coordinator's state, because that is new and
 * its own is established.
 *
 * @param bridge The bridge.
 * @param coordinator The coordinator that it follows.
 * @return Whether it does.
 */
static bool refuses_state(const mad_bridge *bridge,
                          const mad_peer *coordinator) {
    return coordinator->announcement.sender.state_is_new &&
           mad_store_is_established(&bridge->store);
}

/**
 * Whether a bridge has to ask for card settings: once after it has started,
 * and again if they turn out to be lost for its own card, once that is listed.
 *
 * @param bridge The bridge.
 * @return Whether it does.
 */
static bool misses_settings(const mad_bridge *bridge) {
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(&bridge->store), bridge->config.id);
    return !bridge->coordination.has_asked ||
           (mad_card_needs_settings(&bridge->card) && entry != nullptr &&
            entry->card.id == bridge->card.identity.id);
}

/**
 * Whether a bridge should ask its coordinator for the state, because it knows
 * of one that it does not have, or for the settings that come with it.
 *
 * @param bridge The bridge.
 * @return Whether it should.
 */
static bool has_to_ask(const mad_bridge *bridge) {
    const mad_peer *coordinator =
        mad_peers_get(&bridge->peers, bridge->coordination.follows);
    if (coordinator == nullptr || mad_bridge_introduces_itself(bridge)) {
        return false;
    }
    const mad_assembly *assembly = &bridge->store.assembly;
    if (assembly->active && is_worth_asking_for(bridge, assembly->version)) {
        return true;
    }
    const mad_state_version announced = coordinator->announcement.held;
    if (mad_state_version_is_none(announced) ||
        refuses_state(bridge, coordinator) ||
        mad_state_version_equal(announced, bridge->coordination.unfit)) {
        return false;
    }
    return is_wanted(bridge, announced) || misses_settings(bridge);
}

/**
 * Whether a bridge has room for the state that a part belongs to. If not, it
 * remembers that, so that it does not ask for the same state again.
 *
 * @param bridge The bridge.
 * @param part The part.
 * @return Whether it has, as far as the part shows.
 */
static bool has_room(mad_bridge *bridge, const mad_state_part *part) {
    if (mad_state_part_fits(part, bridge->config.abilities.capacity)) {
        return true;
    }
    bridge->coordination.unfit = part->version;
    return false;
}

/**
 * Whether a bridge has to keep its own state, rather than the one whose parts
 * have all arrived.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether it does.
 */
static bool keeps_own(mad_bridge *bridge, mad_instant now) {
    const mad_assembly *arrived = &bridge->store.assembly;
    if (!mad_bridge_is_coordinator(bridge)) {
        return keeps_until(bridge, now).ns != now.ns &&
               !mad_state_data_is_chosen(arrived->bytes, arrived->size);
    }
    const bool takes_over =
        mad_choice_takes_over(&bridge->store, &bridge->peers);
    mad_choice_turn_down(&bridge->coordination.choice,
                         takes_over ? mad_store_held(&bridge->store)->version
                                    : arrived->version);
    return !takes_over;
}

/**
 * Whether a coordinator has asked for a state that it can do without: a
 * chosen one, when its own is established but not chosen.
 *
 * @param bridge The bridge.
 * @return Whether it has.
 */
static bool can_do_without(const mad_bridge *bridge) {
    const mad_peer *peer =
        mad_peers_get(&bridge->peers, bridge->coordination.request.target);
    return mad_bridge_is_coordinator(bridge) && peer != nullptr &&
           peer->message.sender.state_is_chosen &&
           mad_store_is_established(&bridge->store) &&
           !mad_store_held(&bridge->store)->is_chosen;
}

/**
 * Holds the state whose parts have all arrived, unless the bridge has to keep
 * its own.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether the state is now held.
 */
static bool hold(mad_bridge *bridge, mad_instant now) {
    const mad_state_version none = {};
    if (keeps_own(bridge, now)) {
        mad_store_abandon(&bridge->store);
        return false;
    }
    if (!mad_store_finish(&bridge->store)) {
        return false;
    }
    bridge->coordination.unfit = none;
    return true;
}

/**
 * Whether a version is the one that a bridge already holds.
 *
 * @param bridge The bridge.
 * @param version The version.
 * @return Whether it is.
 */
static bool is_held(const mad_bridge *bridge, mad_state_version version) {
    return mad_state_version_equal(version,
                                   mad_store_held(&bridge->store)->version);
}

/**
 * Takes a reply whose parts have all arrived: the state, unless the bridge
 * already holds it, and the settings that came with it.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether the state is now held.
 */
static bool take_whole_reply(mad_bridge *bridge, mad_instant now) {
    const bool follows = !mad_bridge_is_coordinator(bridge);
    const mad_state_version none = {};
    const bool had_state = !is_held(bridge, none);
    const mad_state_kind before = mad_choice_own_kind(&bridge->store);
    if (!(follows && is_held(bridge, bridge->store.assembly.version)) &&
        !hold(bridge, now)) {
        return false;
    }
    const mad_memory_world world = mad_bridge_memory_world(bridge);
    mad_memory_take_reply(&bridge->memory, &world, &bridge->peers,
                          &bridge->store.assembly,
                          !follows && had_state && world.kind > before);
    if (follows) {
        mad_coordination *coordination = &bridge->coordination;
        const mad_state_card *entry = mad_state_find_card(
            mad_store_held(&bridge->store), bridge->config.id);
        coordination->has_asked = true;
        coordination->looked_up = entry != nullptr;
        coordination->looked_up_card = entry != nullptr ? entry->card.id : 0;
    }
    return true;
}

/**
 * Prepares the card settings that go with one part of a reply. Which cards they
 * are for is decided before the first part.
 *
 * @param bridge The bridge.
 * @param reply The reply.
 * @param list Where to put the settings.
 * @return Whether they are all still known. If not, the reply can't go on.
 */
static bool list_settings(const mad_bridge *bridge, mad_state_reply *reply,
                          mad_settings_list *list) {
    const mad_memory_world world = mad_bridge_memory_world(bridge);
    mad_memory_list(&bridge->memory, &world, list);
    if (reply->part == 0) {
        memset(reply->with_settings, 0, sizeof reply->with_settings);
    }
    const size_t count = mad_store_held(&bridge->store)->card_count;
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
 * @param bridge The bridge.
 * @param now The current time.
 * @param reply The reply, which has parts left to send.
 * @param action Where to put it.
 * @return Whether there was anything to send.
 */
static bool send_reply(const mad_bridge *bridge, mad_instant now,
                       mad_state_reply *reply, mad_action *action) {
    const mad_state *held = mad_store_held(&bridge->store);
    action->kind = MAD_ACTION_SEND_FRAME;
    if (mad_state_version_is_none(held->version)) {
        action->frame_size =
            mad_write_no_state_frame(&reply->envelope, action->frame);
        reply->active = false;
        return true;
    }
    if (!mad_state_version_equal(reply->version, held->version)) {
        reply->version = held->version;
        reply->part = 0;
    }
    mad_settings_list settings;
    if (!list_settings(bridge, reply, &settings)) {
        reply->active = false;
        return false;
    }
    action->frame_size = mad_write_state_frame(held, &settings, reply->part,
                                               &reply->envelope, action->frame);
    reply->due = mad_instant_after(now, PART_INTERVAL);
    reply->active = ++reply->part < mad_state_part_count(held, &settings);
    return true;
}

/**
 * Ends a request.
 *
 * @param bridge The bridge.
 * @param received Whether the state is now held.
 * @return The same, as an outcome.
 */
static mad_exchange_outcome finish(mad_bridge *bridge, bool received) {
    mad_exchange_cancel(bridge);
    return received ? MAD_EXCHANGE_RECEIVED : MAD_EXCHANGE_FAILED;
}

/**
 *
 */
void mad_exchange_ask(mad_bridge *bridge, mad_instant now,
                      mad_bridge_id target) {
    mad_exchange_cancel(bridge);
    mad_state_request *request = &bridge->coordination.request;
    request->active = true;
    request->target = target;
    request->sent = 0;
    request->due = now;
}

/**
 *
 */
void mad_exchange_cancel(mad_bridge *bridge) {
    bridge->coordination.request.active = false;
    bridge->coordination.fetch_due.ns = MAD_NEVER;
    mad_store_abandon(&bridge->store);
}

/**
 *
 */
void mad_exchange_lose_link(mad_bridge *bridge) {
    mad_exchange_cancel(bridge);
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        bridge->coordination.replies[i].active = false;
    }
}

/**
 *
 */
void mad_exchange_take_request(mad_bridge *bridge, mad_instant now,
                               mad_bridge_id source, uint16_t request_id) {
    // A repeated request replaces the first, so that each bridge is sent one
    // reply at a time.
    mad_state_reply *slot = nullptr;
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        mad_state_reply *reply = &bridge->coordination.replies[i];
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
    slot->envelope.from = bridge->config.id;
    slot->envelope.to = source;
    slot->envelope.request_id = request_id;
    slot->version = mad_store_held(&bridge->store)->version;
    slot->part = 0;
    slot->due = now;
}

/**
 *
 */
mad_exchange_outcome mad_exchange_take_reply(mad_bridge *bridge,
                                             mad_instant now,
                                             mad_bridge_id source,
                                             const mad_control_header *header,
                                             const uint8_t *body) {
    mad_state_request *request = &bridge->coordination.request;
    if (!request->active || !mad_same_bridge(source, request->target) ||
        header->request_id != request->id) {
        return MAD_EXCHANGE_NOT_ENDED;
    }
    mad_state_part part;
    if (header->result != MAD_RESULT_SUCCESS) {
        return finish(bridge, false);
    }
    if (!mad_read_state_part(body, header->length, &part)) {
        return MAD_EXCHANGE_NOT_ENDED;
    }
    if (!mad_bridge_is_coordinator(bridge) &&
        !is_wanted(bridge, part.version) && !is_held(bridge, part.version)) {
        return finish(bridge, false);
    }
    if (!has_room(bridge, &part)) {
        if (can_do_without(bridge)) {
            const mad_state_version none = {};
            bridge->coordination.unfit = none;
            mad_choice_turn_down(&bridge->coordination.choice, part.version);
            return finish(bridge, false);
        }
        mad_exchange_cancel(bridge);
        return MAD_EXCHANGE_TOO_LARGE;
    }
    request->due = mad_instant_after(now, PARTS_TIMEOUT);
    if (!mad_store_take_part(&bridge->store, &part, header->request_id)) {
        return MAD_EXCHANGE_NOT_ENDED;
    }
    return finish(bridge, take_whole_reply(bridge, now));
}

/**
 *
 */
bool mad_exchange_keeps_state(const mad_bridge *bridge, mad_instant now) {
    const mad_peer *coordinator =
        mad_peers_get(&bridge->peers, bridge->coordination.follows);
    return keeps_until(bridge, now).ns != now.ns ||
           (coordinator != nullptr && refuses_state(bridge, coordinator));
}

/**
 * @internal
 * While a reply is arriving, STATE messages are left alone. Only one state
 * can be put together at a time, and mixing the two would finish neither.
 */
void mad_exchange_take_state(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    mad_state_part part;
    if (mad_bridge_is_coordinator(bridge) ||
        bridge->coordination.request.active ||
        !mad_same_bridge(source, bridge->coordination.follows) ||
        mad_bridge_introduces_itself(bridge) ||
        !mad_read_state_part(body, header->length, &part) ||
        !is_wanted(bridge, part.version)) {
        return;
    }
    // If parts are still missing, the next poll starts the wait again.
    bridge->coordination.fetch_due.ns = MAD_NEVER;
    if (!has_room(bridge, &part)) {
        mad_store_abandon(&bridge->store);
    } else if (mad_store_take_part(&bridge->store, &part, 0)) {
        hold(bridge, now);
    }
}

/**
 *
 */
mad_exchange_outcome mad_exchange_poll(mad_bridge *bridge, mad_instant now) {
    mad_coordination *coordination = &bridge->coordination;
    const mad_state_request *request = &coordination->request;
    if (request->active) {
        const bool given_up =
            mad_instant_reached(request->due, now) && request->sent == TRIES;
        return given_up ? finish(bridge, false) : MAD_EXCHANGE_NOT_ENDED;
    }
    if (mad_bridge_is_coordinator(bridge) || !bridge->link_up ||
        !has_to_ask(bridge)) {
        coordination->fetch_due.ns = MAD_NEVER;
    } else if (coordination->fetch_due.ns == MAD_NEVER) {
        const mad_instant from = keeps_until(bridge, now);
        coordination->fetch_due =
            mad_instant_after(mad_bridge_soon(bridge, from), PARTS_TIMEOUT);
    } else if (mad_instant_reached(coordination->fetch_due, now)) {
        mad_exchange_ask(bridge, now, coordination->follows);
    }
    return MAD_EXCHANGE_NOT_ENDED;
}

/**
 *
 */
bool mad_exchange_send(mad_bridge *bridge, mad_instant now,
                       mad_action *action) {
    mad_coordination *coordination = &bridge->coordination;
    mad_state_request *request = &coordination->request;
    if (request->active && mad_instant_reached(request->due, now)) {
        request->id = mad_commands_next_id(&bridge->commands);
        request->due = mad_instant_after(now, REPLY_TIMEOUT);
        ++request->sent;
        action->kind = MAD_ACTION_SEND_FRAME;
        action->frame_size = mad_write_get_state_frame(
            bridge->config.id, request->target, request->id, action->frame);
        return true;
    }

    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        mad_state_reply *reply = &coordination->replies[i];
        if (reply->active && mad_instant_reached(reply->due, now) &&
            send_reply(bridge, now, reply, action)) {
            return true;
        }
    }
    return false;
}

/**
 *
 */
mad_instant mad_exchange_next_poll(const mad_bridge *bridge) {
    const mad_coordination *coordination = &bridge->coordination;
    mad_instant next = coordination->fetch_due;
    if (coordination->request.active) {
        next = mad_instant_earlier(next, coordination->request.due);
    }
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        if (coordination->replies[i].active) {
            next = mad_instant_earlier(next, coordination->replies[i].due);
        }
    }
    return next;
}
