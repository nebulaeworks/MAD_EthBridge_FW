#include "commands/commands.h"

#include "base/time_units.h"

/** How long to wait for a reply before sending a command again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send a command in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

/** How long a bridge remembers a request that it has carried out. */
static constexpr uint64_t REMEMBER = 1 * MAD_SECOND;

/**
 * Whether two bridge IDs are the same.
 *
 * @param a The first ID.
 * @param b The second ID.
 * @return Whether they are equal.
 */
static bool is_same_bridge(mad_bridge_id a, mad_bridge_id b) {
    return mad_bridge_id_compare(a, b) == 0;
}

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
 * @param commands The commands.
 * @param now The current time.
 * @param source Who sent it.
 * @param id Its REQUEST_ID.
 * @return The record, or nullptr if there is no room. It is not in use if the
 * request is new.
 */
static mad_request_record *find_record(mad_commands *commands, mad_instant now,
                                       mad_bridge_id source, uint16_t id) {
    mad_request_record *room = nullptr;
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &commands->records[i];
        if (record->in_use && !record->is_pending &&
            mad_instant_reached(mad_instant_after(record->taken_at, REMEMBER),
                                now)) {
            record->in_use = false;
        }
        if (record->in_use && record->id == id &&
            is_same_bridge(record->source, source)) {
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
void mad_commands_start(mad_commands *commands, uint16_t first_id) {
    *commands = (mad_commands){.next_id = first_id};
}

/**
 *
 */
uint16_t mad_commands_next_id(mad_commands *commands) {
    if (++commands->next_id == 0) {
        ++commands->next_id;
    }
    return commands->next_id;
}

/**
 *
 */
void mad_commands_ask(mad_commands *commands, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command) {
    mad_command_request *request = &commands->requests[user];
    request->active = true;
    request->ended = false;
    request->target = target;
    request->command = *command;
    request->id = mad_commands_next_id(commands);
    request->sent = 0;
    request->due = now;
    if (!commands->link_up) {
        give_up(request);
    }
}

/**
 *
 */
bool mad_commands_is_active(const mad_commands *commands,
                            mad_command_user user) {
    return commands->requests[user].active;
}

/**
 *
 */
const mad_command_request *mad_commands_take_ended(mad_commands *commands,
                                                   mad_command_user user) {
    mad_command_request *request = &commands->requests[user];
    if (!request->ended) {
        return nullptr;
    }
    request->ended = false;
    return request;
}

/**
 *
 */
void mad_commands_cancel(mad_commands *commands, mad_command_user user) {
    commands->requests[user].active = false;
    commands->requests[user].ended = false;
}

/**
 *
 */
void mad_commands_set_link(mad_commands *commands, bool up) {
    commands->link_up = up;
    if (up) {
        return;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &commands->requests[i];
        if (request->active) {
            give_up(request);
        }
    }
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        commands->records[i].reply_due = false;
    }
}

/**
 *
 */
bool mad_commands_take_request(mad_commands *commands, mad_instant now,
                               mad_bridge_id source,
                               const mad_control_header *header,
                               uint8_t *place) {
    mad_request_record *record =
        find_record(commands, now, source, header->request_id);
    if (record == nullptr) {
        return false;
    }
    record->taken_at = now;
    if (record->in_use) {
        record->reply_due = !record->is_pending;
        return false;
    }
    record->in_use = true;
    record->is_event = header->message == MAD_MESSAGE_EVENT;
    record->source = source;
    record->id = header->request_id;
    record->is_pending = true;
    record->reply_due = false;
    *place = (uint8_t)(record - commands->records);
    return true;
}

/**
 *
 */
void mad_commands_reply(mad_commands *commands, uint8_t place,
                        const mad_command_reply *reply) {
    mad_request_record *record = &commands->records[place];
    record->is_pending = false;
    record->reply_due = commands->link_up;
    record->reply = *reply;
}

/**
 *
 */
void mad_commands_forget(mad_commands *commands, uint8_t place) {
    commands->records[place].in_use = false;
}

/**
 *
 */
void mad_commands_take_reply(mad_commands *commands, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    mad_command_reply reply;
    if (!mad_read_command_reply(header, body, &reply)) {
        return;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &commands->requests[i];
        if (request->active && request->sent > 0 &&
            header->request_id == request->id &&
            is_same_bridge(source, request->target)) {
            request->active = false;
            request->ended = true;
            request->reply = reply;
        }
    }
}

/**
 *
 */
void mad_commands_poll(mad_commands *commands, mad_instant now) {
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &commands->requests[i];
        if (request->active && request->sent == TRIES &&
            mad_instant_reached(request->due, now)) {
            give_up(request);
        }
    }
}

/**
 * Finds the next reply to send.
 *
 * @param commands The commands.
 * @param own The bridge itself, which it comes from.
 * @param action Where to put it.
 * @return Whether there was one.
 */
static bool send_reply(mad_commands *commands, mad_bridge_id own,
                       mad_action *action) {
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &commands->records[i];
        if (record->reply_due) {
            record->reply_due = false;
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size =
                record->is_event
                    ? mad_write_event_reply_frame(own, record->source,
                                                  record->id, action->frame)
                    : mad_write_command_reply_frame(&record->reply, own,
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
bool mad_commands_send(mad_commands *commands, mad_bridge_id own,
                       mad_instant now, mad_action *action) {
    if (send_reply(commands, own, action)) {
        return true;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &commands->requests[i];
        if (request->active && mad_instant_reached(request->due, now)) {
            ++request->sent;
            request->due = mad_instant_after(now, REPLY_TIMEOUT);
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size =
                mad_write_command_frame(&request->command, own, request->target,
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
mad_instant mad_commands_next_poll(const mad_commands *commands) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        const mad_command_request *request = &commands->requests[i];
        if (request->active) {
            next = mad_instant_earlier(next, request->due);
        }
    }
    return next;
}
