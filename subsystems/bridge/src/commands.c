#include "base/time_units.h"
#include "internal.h"

/** How long to wait for a reply before sending a command again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send a command in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

/** How long a bridge remembers a request that it has carried out. */
static constexpr uint64_t REMEMBER = 1 * MAD_SECOND;

/**
 * Whether a record can be used for another request.
 *
 * @internal
 * If too many arrive in a second, the oldest one that is finished has to go.
 *
 * @param record The record.
 * @param best The best one so far, or nullptr.
 * @return Whether it is a better choice.
 */
static bool is_better_room(const mad_request_record *record,
                           const mad_request_record *best) {
    if (record->in_use && (record->is_pending || record->reply_due)) {
        return false;
    }
    if (best == nullptr) {
        return true;
    }
    return best->in_use &&
           (!record->in_use || record->taken_at.ns < best->taken_at.ns);
}

/**
 * Finds the record of a request that has been received before, or room for a
 * new one.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param id Its REQUEST_ID.
 * @return The record, or nullptr if there is no room. It is not in use if the
 * request is new.
 */
static mad_request_record *find_record(mad_bridge *bridge, mad_instant now,
                                       mad_bridge_id source, uint16_t id) {
    mad_request_record *room = nullptr;
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &bridge->coordination.records[i];
        if (record->in_use && !record->is_pending &&
            mad_instant_reached(mad_instant_after(record->taken_at, REMEMBER),
                                now)) {
            record->in_use = false;
        }
        if (record->in_use && record->id == id &&
            mad_same_bridge(record->source, source)) {
            return record;
        }
        if (is_better_room(record, room)) {
            room = record;
        }
    }
    if (room != nullptr) {
        room->in_use = false;
    }
    return room;
}

/**
 * Ends a request that nobody has replied to.
 *
 * @param request The request.
 */
static void give_up(mad_command_request *request) {
    const mad_command_reply none = {.result = MAD_RESULT_NO_ANSWER};
    request->active = false;
    request->ended = true;
    request->reply = none;
}

/**
 *
 */
void mad_commands_ask(mad_bridge *bridge, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command) {
    mad_command_request *request = &bridge->coordination.commands[user];
    request->active = true;
    request->ended = false;
    request->target = target;
    request->command = *command;
    request->id = mad_bridge_next_request_id(bridge);
    request->sent = 0;
    request->due = now;
    if (!bridge->link_up) {
        give_up(request);
    }
}

/**
 *
 */
const mad_command_request *mad_commands_take_ended(mad_bridge *bridge,
                                                   mad_command_user user) {
    mad_command_request *request = &bridge->coordination.commands[user];
    if (!request->ended) {
        return nullptr;
    }
    request->ended = false;
    return request;
}

/**
 *
 */
void mad_commands_cancel(mad_bridge *bridge, mad_command_user user) {
    bridge->coordination.commands[user].active = false;
    bridge->coordination.commands[user].ended = false;
}

/**
 *
 */
void mad_commands_lose_link(mad_bridge *bridge) {
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &bridge->coordination.commands[i];
        if (request->active) {
            give_up(request);
        }
    }
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        bridge->coordination.records[i].reply_due = false;
    }
}

/**
 *
 */
mad_request_record *
mad_commands_take_request(mad_bridge *bridge, mad_instant now,
                          mad_bridge_id source,
                          const mad_control_header *header) {
    mad_request_record *record =
        find_record(bridge, now, source, header->request_id);
    if (record == nullptr) {
        return nullptr;
    }
    record->taken_at = now;
    if (record->in_use) {
        record->reply_due = !record->is_pending;
        return nullptr;
    }
    record->in_use = true;
    record->is_event = header->message == MAD_MESSAGE_EVENT;
    record->source = source;
    record->id = header->request_id;
    record->is_pending = true;
    record->reply_due = false;
    return record;
}

/**
 *
 */
void mad_commands_reply(const mad_bridge *bridge, mad_request_record *record,
                        const mad_command_reply *reply) {
    record->is_pending = false;
    record->reply_due = bridge->link_up;
    record->reply = *reply;
}

/**
 *
 */
void mad_commands_take_reply(mad_bridge *bridge, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    mad_command_reply reply;
    if (!mad_read_command_reply(header, body, &reply)) {
        return;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &bridge->coordination.commands[i];
        if (request->active && request->sent > 0 &&
            header->request_id == request->id &&
            mad_same_bridge(source, request->target)) {
            request->active = false;
            request->ended = true;
            request->reply = reply;
        }
    }
}

/**
 *
 */
void mad_commands_poll(mad_bridge *bridge, mad_instant now) {
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &bridge->coordination.commands[i];
        if (request->active && request->sent == TRIES &&
            mad_instant_reached(request->due, now)) {
            give_up(request);
        }
    }
}

/**
 * Finds the next reply to send.
 *
 * @param bridge The bridge.
 * @param action Where to put it.
 * @return Whether there was one.
 */
static bool send_reply(mad_bridge *bridge, mad_action *action) {
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &bridge->coordination.records[i];
        if (record->reply_due) {
            const mad_bridge_id from = bridge->config.id;
            record->reply_due = false;
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size =
                record->is_event
                    ? mad_write_event_reply_frame(from, record->source,
                                                  record->id, action->frame)
                    : mad_write_command_reply_frame(&record->reply, from,
                                                    record->source, record->id,
                                                    action->frame);
            return true;
        }
    }
    return false;
}

/**
 *
 */
bool mad_commands_send(mad_bridge *bridge, mad_instant now,
                       mad_action *action) {
    if (send_reply(bridge, action)) {
        return true;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &bridge->coordination.commands[i];
        if (request->active && mad_instant_reached(request->due, now)) {
            ++request->sent;
            request->due = mad_instant_after(now, REPLY_TIMEOUT);
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size = mad_write_command_frame(
                &request->command, bridge->config.id, request->target,
                request->id, action->frame);
            return true;
        }
    }
    return false;
}

/**
 * @internal
 * Replies are sent as soon as their commands have been carried out, so there is
 * never one left to wait for.
 */
mad_instant mad_commands_next_poll(const mad_bridge *bridge) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        const mad_command_request *request = &bridge->coordination.commands[i];
        if (request->active) {
            next = mad_instant_earlier(next, request->due);
        }
    }
    return next;
}
