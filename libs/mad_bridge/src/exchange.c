#include <string.h>

#include "internal.h"
#include "time_units.h"

/** How long to wait for a reply before asking again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to ask in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

/** How long to wait for the rest of a state after each part of it, or for the
 * first part once the state is known to exist. */
static constexpr uint64_t PARTS_TIMEOUT = 100 * MAD_MS;

/** Time between the parts of a reply. */
static constexpr uint64_t PART_INTERVAL = 1 * MAD_MS;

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
    if (!mad_same_bridge(version.coordinator, bridge->coordination.follows) ||
        mad_state_version_equal(version, bridge->coordination.unfit)) {
        return false;
    }
    return !mad_same_bridge(held.coordinator, version.coordinator) ||
           mad_state_version_newer(version, held);
}

/**
 * Whether a bridge knows of a state that it should have, and does not.
 *
 * @param bridge The bridge.
 * @return Whether it does.
 */
static bool misses_state(const mad_bridge *bridge) {
    const mad_peer *coordinator =
        mad_bridge_find_peer(bridge, bridge->coordination.follows);
    if (coordinator == nullptr) {
        return false;
    }
    const mad_coordinator_message *announced = &coordinator->announcement;
    const bool refused = announced->sender.state_is_new &&
                         mad_store_is_established(&bridge->store);
    const mad_assembly *assembly = &bridge->store.assembly;
    return (is_wanted(bridge, announced->held) && !refused) ||
           (assembly->active && is_wanted(bridge, assembly->version));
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
 * Holds the state whose parts have all arrived.
 *
 * @param bridge The bridge.
 * @return Whether the state is now held.
 */
static bool hold(mad_bridge *bridge) {
    const mad_state_version none = {};
    if (!mad_store_finish(&bridge->store)) {
        return false;
    }
    bridge->coordination.unfit = none;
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
        !is_wanted(bridge, part.version)) {
        return finish(bridge, false);
    }
    if (!has_room(bridge, &part)) {
        mad_exchange_cancel(bridge);
        return MAD_EXCHANGE_TOO_LARGE;
    }
    request->due = mad_instant_after(now, PARTS_TIMEOUT);
    if (!mad_store_take_part(&bridge->store, &part, header->request_id)) {
        return MAD_EXCHANGE_NOT_ENDED;
    }
    return finish(bridge, hold(bridge));
}

/**
 * @internal
 * While a reply is arriving, STATE messages are left alone. Only one state
 * can be put together at a time, and mixing the two would finish neither.
 */
void mad_exchange_take_state(mad_bridge *bridge, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    mad_state_part part;
    if (mad_bridge_is_coordinator(bridge) ||
        bridge->coordination.request.active ||
        !mad_same_bridge(source, bridge->coordination.follows) ||
        !mad_read_state_part(body, header->length, &part) ||
        !is_wanted(bridge, part.version)) {
        return;
    }
    // If parts are still missing, the next poll starts the wait again.
    bridge->coordination.fetch_due.ns = MAD_NEVER;
    if (!has_room(bridge, &part)) {
        mad_store_abandon(&bridge->store);
    } else if (mad_store_take_part(&bridge->store, &part, 0)) {
        hold(bridge);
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
        !misses_state(bridge)) {
        coordination->fetch_due.ns = MAD_NEVER;
    } else if (coordination->fetch_due.ns == MAD_NEVER) {
        coordination->fetch_due =
            mad_instant_after(mad_bridge_soon(bridge, now), PARTS_TIMEOUT);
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
        // 0 stands for a state that was not asked for.
        if (++coordination->next_request_id == 0) {
            ++coordination->next_request_id;
        }
        request->id = coordination->next_request_id;
        request->due = mad_instant_after(now, REPLY_TIMEOUT);
        ++request->sent;
        action->kind = MAD_ACTION_SEND_FRAME;
        action->frame_size = mad_write_get_state_frame(
            bridge->config.id, request->target, request->id, action->frame);
        return true;
    }

    const mad_state *held = mad_store_held(&bridge->store);
    for (size_t i = 0; i < MAD_REPLIES_MAX; ++i) {
        mad_state_reply *reply = &coordination->replies[i];
        if (!reply->active || !mad_instant_reached(reply->due, now)) {
            continue;
        }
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
        action->frame_size = mad_write_state_frame(
            held, reply->part, &reply->envelope, action->frame);
        reply->due = mad_instant_after(now, PART_INTERVAL);
        reply->active = ++reply->part < mad_state_part_count(held);
        return true;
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
