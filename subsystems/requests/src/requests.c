#include "requests/requests.h"

#include "base/time_units.h"

/** How long to wait for a reply before sending a command or an event again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send a command or an event in all: once, then three times
 * more. */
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
 * @param requests The requests.
 * @param now The current time.
 * @param source Who sent it.
 * @param id Its REQUEST_ID.
 * @return The record, or nullptr if there is no room. It is not in use if the
 * request is new.
 */
static mad_request_record *find_record(mad_requests *requests, mad_instant now,
                                       mad_bridge_id source, uint16_t id) {
    mad_request_record *room = nullptr;
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &requests->records[i];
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
 * Whether an entry is being used, which is when an EVENT is on its way or
 * waits to be sent.
 *
 * @param delivery The entry.
 * @return Whether it is.
 */
static bool is_busy(const mad_event_delivery *delivery) {
    return delivery->is_active || delivery->waiting.flags != 0;
}

/**
 * Finds the entry that is used for the events to one bridge.
 *
 * @param requests The requests.
 * @param target The bridge.
 * @return The entry, or nullptr if there are no events for it.
 */
static mad_event_delivery *find_busy(mad_requests *requests,
                                     mad_bridge_id target) {
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        mad_event_delivery *delivery = &requests->deliveries[i];
        if (is_busy(delivery) && is_same_bridge(delivery->bridge, target)) {
            return delivery;
        }
    }
    return nullptr;
}

/**
 * Finds an entry that is not used, and starts it for one bridge.
 *
 * @param requests The requests.
 * @param target The bridge.
 * @return The entry, or nullptr if they are all in use.
 */
static mad_event_delivery *take_free(mad_requests *requests,
                                     mad_bridge_id target) {
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        mad_event_delivery *delivery = &requests->deliveries[i];
        if (!is_busy(delivery)) {
            *delivery = (mad_event_delivery){.bridge = target};
            return delivery;
        }
    }
    return nullptr;
}

/**
 * Gives up on an EVENT that nobody has replied to, and sends the one that has
 * been waiting.
 *
 * @param requests The requests.
 * @param now The current time.
 * @param delivery The entry.
 */
static void advance(mad_requests *requests, mad_instant now,
                    mad_event_delivery *delivery) {
    if (delivery->is_active && delivery->sent == TRIES &&
        mad_instant_reached(delivery->due, now)) {
        delivery->is_active = false;
    }
    if (!delivery->is_active && delivery->waiting.flags != 0) {
        delivery->is_active = true;
        delivery->event = delivery->waiting;
        delivery->waiting.flags = 0;
        delivery->id = mad_requests_next_id(requests);
        delivery->sent = 0;
        delivery->due = now;
    }
}

/**
 *
 */
void mad_requests_start(mad_requests *requests, uint16_t first_id) {
    *requests = (mad_requests){.next_id = first_id};
}

/**
 *
 */
uint16_t mad_requests_next_id(mad_requests *requests) {
    if (++requests->next_id == 0) {
        ++requests->next_id;
    }
    return requests->next_id;
}

/**
 *
 */
void mad_requests_ask(mad_requests *requests, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command) {
    mad_command_request *request = &requests->asked[user];
    request->active = true;
    request->ended = false;
    request->target = target;
    request->command = *command;
    request->id = mad_requests_next_id(requests);
    request->sent = 0;
    request->due = now;
    if (!requests->link_up) {
        give_up(request);
    }
}

/**
 *
 */
bool mad_requests_is_active(const mad_requests *requests,
                            mad_command_user user) {
    return requests->asked[user].active;
}

/**
 *
 */
const mad_command_request *mad_requests_take_ended(mad_requests *requests,
                                                   mad_command_user user) {
    mad_command_request *request = &requests->asked[user];
    if (!request->ended) {
        return nullptr;
    }
    request->ended = false;
    return request;
}

/**
 *
 */
void mad_requests_cancel(mad_requests *requests, mad_command_user user) {
    requests->asked[user].active = false;
    requests->asked[user].ended = false;
}

/**
 *
 */
void mad_requests_set_link(mad_requests *requests, bool up) {
    requests->link_up = up;
    if (up) {
        return;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &requests->asked[i];
        if (request->active) {
            give_up(request);
        }
    }
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        requests->deliveries[i] = (mad_event_delivery){};
    }
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        requests->records[i].reply_due = false;
    }
}

/**
 *
 */
void mad_requests_notify(mad_requests *requests, mad_instant now,
                         mad_bridge_id target,
                         const mad_card_event *interrupt) {
    if (!requests->link_up) {
        return;
    }
    mad_event_delivery *delivery = find_busy(requests, target);
    if (delivery == nullptr) {
        delivery = take_free(requests, target);
    }
    if (delivery == nullptr) {
        return;
    }
    const bool is_same = delivery->waiting.card.value == interrupt->card.value;
    delivery->waiting.flags =
        (uint16_t)(interrupt->flags | (is_same ? delivery->waiting.flags : 0));
    delivery->waiting.card = interrupt->card;
    advance(requests, now, delivery);
}

/**
 *
 */
bool mad_requests_take_request(mad_requests *requests, mad_instant now,
                               mad_bridge_id source,
                               const mad_control_header *header,
                               uint8_t *place) {
    mad_request_record *record =
        find_record(requests, now, source, header->request_id);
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
    *place = (uint8_t)(record - requests->records);
    return true;
}

/**
 *
 */
void mad_requests_reply(mad_requests *requests, uint8_t place,
                        const mad_command_reply *reply) {
    mad_request_record *record = &requests->records[place];
    record->is_pending = false;
    record->reply_due = requests->link_up;
    record->reply = *reply;
}

/**
 *
 */
void mad_requests_forget(mad_requests *requests, uint8_t place) {
    requests->records[place].in_use = false;
}

/**
 *
 */
void mad_requests_take_reply(mad_requests *requests, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    if (header->message == MAD_MESSAGE_EVENT) {
        mad_event_delivery *delivery = find_busy(requests, source);
        if (delivery != nullptr && delivery->sent > 0 &&
            header->request_id == delivery->id) {
            delivery->is_active = false;
        }
        return;
    }
    mad_command_reply reply;
    if (!mad_read_command_reply(header, body, &reply)) {
        return;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &requests->asked[i];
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
void mad_requests_poll(mad_requests *requests, mad_instant now) {
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &requests->asked[i];
        if (request->active && request->sent == TRIES &&
            mad_instant_reached(request->due, now)) {
            give_up(request);
        }
    }
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        advance(requests, now, &requests->deliveries[i]);
    }
}

/**
 * Finds the next reply to send.
 *
 * @param requests The requests.
 * @param own The bridge itself, which it comes from.
 * @param frame Where to put it.
 * @return Whether there was one.
 */
static bool send_reply(mad_requests *requests, mad_bridge_id own,
                       mad_frame *frame) {
    for (size_t i = 0; i < MAD_RECORDS_MAX; ++i) {
        mad_request_record *record = &requests->records[i];
        if (record->reply_due) {
            record->reply_due = false;
            frame->size =
                record->is_event
                    ? mad_write_event_reply_frame(own, record->source,
                                                  record->id, frame->bytes)
                    : mad_write_command_reply_frame(&record->reply, own,
                                                    record->source, record->id,
                                                    frame->bytes);
            return true;
        }
    }
    return false;
}

/**
 *
 */
bool mad_requests_send(mad_requests *requests, mad_bridge_id own,
                       mad_instant now, mad_frame *frame) {
    if (send_reply(requests, own, frame)) {
        return true;
    }
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        mad_command_request *request = &requests->asked[i];
        if (request->active && mad_instant_reached(request->due, now)) {
            ++request->sent;
            request->due = mad_instant_after(now, REPLY_TIMEOUT);
            frame->size =
                mad_write_command_frame(&request->command, own, request->target,
                                        request->id, frame->bytes);
            return true;
        }
    }
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        mad_event_delivery *delivery = &requests->deliveries[i];
        if (delivery->is_active && mad_instant_reached(delivery->due, now)) {
            ++delivery->sent;
            delivery->due = mad_instant_after(now, REPLY_TIMEOUT);
            frame->size =
                mad_write_event_frame(&delivery->event, own, delivery->bridge,
                                      delivery->id, frame->bytes);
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
mad_instant mad_requests_next_poll(const mad_requests *requests) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < MAD_USER_COUNT; ++i) {
        const mad_command_request *request = &requests->asked[i];
        if (request->active) {
            next = mad_instant_earlier(next, request->due);
        }
    }
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        const mad_event_delivery *delivery = &requests->deliveries[i];
        if (delivery->is_active) {
            next = mad_instant_earlier(next, delivery->due);
        }
    }
    return next;
}
