#include "wire/wire.h"

#include <string.h>

#include "wire/bytes.h"
#include "wire/frame.h"

/** Where each field of a BRIDGE message starts. */
enum bridge_offset {
    /** Coordinator it follows. */
    AT_FOLLOWS = 8,
    /** Flags that only this version defines. */
    AT_BRIDGE_FLAGS = 14,
    /** State version it holds. */
    AT_HELD = 16,
    /** Declared values. */
    AT_DECLARED = 32,
    /** STATUS register. */
    AT_STATUS = 56,
    /** Card faults. */
    AT_FAULTS = 58,
    /** Restart count. */
    AT_RESTARTS = 60,
    /** Card settings. */
    AT_SETTINGS = 64
};

/** Where each field of a COORDINATOR message starts. */
enum coordinator_offset {
    /** State version it holds. */
    AT_COORDINATOR_HELD = 8,
    /** How many bridges follow it. */
    AT_FOLLOWERS = 24
};

/** Bytes in a COMMAND message, before the values. */
static constexpr size_t COMMAND_SIZE = 16;

/** Bytes in an EVENT message. */
static constexpr size_t EVENT_SIZE = 4;

/** Bits of the FLAGS field. */
enum sender_flag {
    /** The bridge has a card. */
    SENDER_HAS_CARD = 1 << 0,
    /** Startup is complete. */
    SENDER_STARTUP_COMPLETE = 1 << 1,
    /** The state it holds is new. */
    SENDER_STATE_IS_NEW = 1 << 2,
    /** The state it holds is chosen. */
    SENDER_STATE_IS_CHOSEN = 1 << 3
};

/** Bits of the BRIDGE_FLAGS field. */
enum bridge_flag {
    /** The clock is synchronised. */
    BRIDGE_SYNCHRONISED = 1 << 0,
    /** The card's settings are lost. */
    BRIDGE_SETTINGS_LOST = 1 << 1,
    /** The card's settings are untouched. */
    BRIDGE_SETTINGS_UNTOUCHED = 1 << 2
};

/**
 * Writes who a message is from, which takes MAD_SENDER_SIZE bytes.
 *
 * @param at Where to write it.
 * @param sender The sender.
 */
static void put_sender(uint8_t *at, const mad_sender *sender) {
    mad_put_id(at, sender->id);
    at[6] = (uint8_t)((sender->has_card ? SENDER_HAS_CARD : 0) |
                      (sender->startup_complete ? SENDER_STARTUP_COMPLETE : 0) |
                      (sender->state_is_new ? SENDER_STATE_IS_NEW : 0) |
                      (sender->state_is_chosen ? SENDER_STATE_IS_CHOSEN : 0));
    at[7] = 0;
}

/**
 *
 */
bool mad_state_version_equal(mad_state_version a, mad_state_version b) {
    return a.generation == b.generation && a.change == b.change &&
           mad_bridge_id_compare(a.coordinator, b.coordinator) == 0 &&
           a.session == b.session;
}

/**
 *
 */
bool mad_state_version_is_none(mad_state_version version) {
    return version.generation == 0;
}

/**
 *
 */
uint32_t mad_generation_after(uint32_t generation) {
    return generation == UINT32_MAX ? 1 : generation + 1;
}

/**
 *
 */
bool mad_generation_higher(uint32_t a, uint32_t b) {
    if (a == 0 || b == 0) {
        return a != 0 && b == 0;
    }
    // Counting past the largest number skips 0, which saves a step.
    const uint32_t steps = a >= b ? a - b : a - b - 1;
    return steps != 0 && steps < UINT32_C(1) << 31U;
}

/**
 *
 */
bool mad_state_version_newer(mad_state_version a, mad_state_version b) {
    return a.generation != b.generation
               ? mad_generation_higher(a.generation, b.generation)
               : a.change > b.change;
}

/**
 *
 */
bool mad_read_ethernet(const uint8_t *bytes, size_t size,
                       mad_ethernet_frame *frame) {
    if (size < MAD_ETHERNET_HEADER_SIZE) {
        return false;
    }
    frame->destination = mad_get_id(bytes);
    frame->source = mad_get_id(bytes + 6);
    frame->ethertype = mad_get_u16(bytes + 12);
    frame->payload = bytes + MAD_ETHERNET_HEADER_SIZE;
    frame->payload_size = size - MAD_ETHERNET_HEADER_SIZE;
    return true;
}

/**
 *
 */
bool mad_read_control_header(const uint8_t *payload, size_t size,
                             mad_control_header *header) {
    if (size < MAD_CONTROL_HEADER_SIZE) {
        return false;
    }
    header->version = payload[0];
    header->type = payload[1];
    header->message = payload[2];
    header->result = payload[3];
    header->request_id = mad_get_u16(payload + 4);
    header->length = mad_get_u16(payload + 6);
    return header->length <= size - MAD_CONTROL_HEADER_SIZE;
}

/**
 *
 */
bool mad_read_sender(const uint8_t *body, size_t size, mad_sender *sender) {
    if (size < MAD_SENDER_SIZE) {
        return false;
    }
    sender->id = mad_get_id(body);
    sender->has_card = (body[6] & SENDER_HAS_CARD) != 0;
    sender->startup_complete = (body[6] & SENDER_STARTUP_COMPLETE) != 0;
    sender->state_is_new = (body[6] & SENDER_STATE_IS_NEW) != 0;
    sender->state_is_chosen =
        !sender->state_is_new && (body[6] & SENDER_STATE_IS_CHOSEN) != 0;
    return true;
}

/**
 *
 */
bool mad_read_bridge_message(const uint8_t *body, size_t size,
                             mad_bridge_message *message) {
    if (size != MAD_BRIDGE_MESSAGE_SIZE ||
        !mad_read_sender(body, size, &message->sender)) {
        return false;
    }
    message->follows = mad_get_id(body + AT_FOLLOWS);
    message->synchronised = (body[AT_BRIDGE_FLAGS] & BRIDGE_SYNCHRONISED) != 0;
    message->settings_lost =
        (body[AT_BRIDGE_FLAGS] & BRIDGE_SETTINGS_LOST) != 0;
    message->settings_untouched =
        !message->settings_lost &&
        (body[AT_BRIDGE_FLAGS] & BRIDGE_SETTINGS_UNTOUCHED) != 0;
    message->held = mad_get_version(body + AT_HELD);
    mad_get_declared(body + AT_DECLARED, &message->card, &message->abilities);
    message->status = mad_get_u16(body + AT_STATUS);
    message->faults = mad_get_u16(body + AT_FAULTS);
    message->restarts = mad_get_u16(body + AT_RESTARTS);
    mad_get_settings(body + AT_SETTINGS, &message->settings);
    return true;
}

/**
 *
 */
size_t mad_write_bridge_frame(const mad_bridge_message *message,
                              uint8_t *bytes) {
    memset(bytes, 0, MAD_BRIDGE_FRAME_SIZE);
    const mad_frame_header header = {.to = MAD_CONTROL_TO_ALL,
                                     .from = message->sender.id,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_BRIDGE,
                                     .length = MAD_BRIDGE_MESSAGE_SIZE};
    uint8_t *body = mad_put_frame_header(bytes, &header);

    put_sender(body, &message->sender);
    mad_put_id(body + AT_FOLLOWS, message->follows);
    body[AT_BRIDGE_FLAGS] =
        (uint8_t)((message->synchronised ? BRIDGE_SYNCHRONISED : 0) |
                  (message->settings_lost ? BRIDGE_SETTINGS_LOST : 0) |
                  (message->settings_untouched ? BRIDGE_SETTINGS_UNTOUCHED
                                               : 0));
    mad_put_version(body + AT_HELD, &message->held);
    mad_put_declared(body + AT_DECLARED, &message->card, &message->abilities);
    mad_put_u16(body + AT_STATUS, message->status);
    mad_put_u16(body + AT_FAULTS, message->faults);
    mad_put_u16(body + AT_RESTARTS, message->restarts);
    mad_put_settings(body + AT_SETTINGS, &message->settings);
    return MAD_BRIDGE_FRAME_SIZE;
}

/**
 *
 */
bool mad_read_coordinator_message(const uint8_t *body, size_t size,
                                  mad_coordinator_message *message) {
    if (size != MAD_COORDINATOR_MESSAGE_SIZE ||
        !mad_read_sender(body, size, &message->sender)) {
        return false;
    }
    message->held = mad_get_version(body + AT_COORDINATOR_HELD);
    message->followers = mad_get_u16(body + AT_FOLLOWERS);
    return true;
}

/**
 *
 */
size_t mad_write_coordinator_frame(const mad_coordinator_message *message,
                                   uint8_t *bytes) {
    const mad_frame_header header = {.to = MAD_CONTROL_TO_ALL,
                                     .from = message->sender.id,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_COORDINATOR,
                                     .length = MAD_COORDINATOR_MESSAGE_SIZE};
    uint8_t *body = mad_put_frame_header(bytes, &header);
    memset(body, 0, MAD_COORDINATOR_MESSAGE_SIZE);
    put_sender(body, &message->sender);
    mad_put_version(body + AT_COORDINATOR_HELD, &message->held);
    mad_put_u16(body + AT_FOLLOWERS, message->followers);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE +
           MAD_COORDINATOR_MESSAGE_SIZE;
}

/**
 *
 */
size_t mad_write_get_state_frame(mad_bridge_id from, mad_bridge_id to,
                                 uint16_t request_id, uint8_t *bytes) {
    const mad_frame_header header = {.to = to,
                                     .from = from,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_GET_STATE,
                                     .request_id = request_id};
    mad_put_frame_header(bytes, &header);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
}

/**
 *
 */
bool mad_read_command(const uint8_t *body, size_t size, mad_command *command) {
    if (size < COMMAND_SIZE) {
        return false;
    }
    const uint8_t opcode = body[5];
    const uint8_t count = body[6];
    const size_t values = opcode == MAD_OPCODE_WRITE ? count : 0;
    if (opcode > MAD_OPCODE_READ || count == 0 || count > MAD_VALUES_MAX ||
        size != COMMAND_SIZE + 2 * values) {
        return false;
    }
    memset(command, 0, sizeof *command);
    command->controller.value = mad_get_u16(body);
    command->target.value = mad_get_u16(body + 2);
    command->address = body[4];
    command->opcode = (mad_opcode)opcode;
    command->count = count;
    command->route_dest = mad_get_u16(body + 8);
    command->route_input = mad_get_u16(body + 10);
    command->route_source = mad_get_u16(body + 12);
    for (size_t i = 0; i < values; ++i) {
        command->values[i] = mad_get_u16(body + COMMAND_SIZE + 2 * i);
    }
    return true;
}

/**
 *
 */
size_t mad_write_command_frame(const mad_command *command, mad_bridge_id from,
                               mad_bridge_id to, uint16_t request_id,
                               uint8_t *bytes) {
    const size_t values =
        command->opcode == MAD_OPCODE_WRITE ? command->count : 0;
    const size_t size = COMMAND_SIZE + 2 * values;
    const mad_frame_header header = {.to = to,
                                     .from = from,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_COMMAND,
                                     .request_id = request_id,
                                     .length = (uint16_t)size};
    uint8_t *body = mad_put_frame_header(bytes, &header);
    memset(body, 0, COMMAND_SIZE);
    mad_put_u16(body, command->controller.value);
    mad_put_u16(body + 2, command->target.value);
    body[4] = command->address;
    body[5] = command->opcode;
    body[6] = command->count;
    mad_put_u16(body + 8, command->route_dest);
    mad_put_u16(body + 10, command->route_input);
    mad_put_u16(body + 12, command->route_source);
    for (size_t i = 0; i < values; ++i) {
        mad_put_u16(body + COMMAND_SIZE + 2 * i, command->values[i]);
    }
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE + size;
}

/**
 *
 */
bool mad_read_command_reply(const mad_control_header *header,
                            const uint8_t *body, mad_command_reply *reply) {
    const size_t count = header->length / 2;
    if (header->length % 2 != 0 || count > MAD_VALUES_MAX ||
        header->result > MAD_RESULT_REFUSED ||
        (header->result != MAD_RESULT_SUCCESS && count != 0)) {
        return false;
    }
    memset(reply, 0, sizeof *reply);
    reply->result = (mad_result)header->result;
    reply->count = (uint8_t)count;
    for (size_t i = 0; i < count; ++i) {
        reply->values[i] = mad_get_u16(body + 2 * i);
    }
    return true;
}

/**
 *
 */
size_t mad_write_command_reply_frame(const mad_command_reply *reply,
                                     mad_bridge_id from, mad_bridge_id to,
                                     uint16_t request_id, uint8_t *bytes) {
    const size_t size = 2 * (size_t)reply->count;
    const mad_frame_header header = {.to = to,
                                     .from = from,
                                     .type = MAD_FRAME_REPLY,
                                     .message = MAD_MESSAGE_COMMAND,
                                     .result = reply->result,
                                     .request_id = request_id,
                                     .length = (uint16_t)size};
    uint8_t *body = mad_put_frame_header(bytes, &header);
    for (size_t i = 0; i < reply->count; ++i) {
        mad_put_u16(body + 2 * i, reply->values[i]);
    }
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE + size;
}

/**
 *
 */
bool mad_read_event(const uint8_t *body, size_t size, mad_card_event *event) {
    if (size != EVENT_SIZE) {
        return false;
    }
    event->card.value = mad_get_u16(body);
    event->flags = mad_get_u16(body + 2);
    return true;
}

/**
 *
 */
size_t mad_write_event_frame(const mad_card_event *event, mad_bridge_id from,
                             mad_bridge_id to, uint16_t request_id,
                             uint8_t *bytes) {
    const mad_frame_header header = {.to = to,
                                     .from = from,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_EVENT,
                                     .request_id = request_id,
                                     .length = EVENT_SIZE};
    uint8_t *body = mad_put_frame_header(bytes, &header);
    mad_put_u16(body, event->card.value);
    mad_put_u16(body + 2, event->flags);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE + EVENT_SIZE;
}

/**
 *
 */
size_t mad_write_event_reply_frame(mad_bridge_id from, mad_bridge_id to,
                                   uint16_t request_id, uint8_t *bytes) {
    const mad_frame_header header = {.to = to,
                                     .from = from,
                                     .type = MAD_FRAME_REPLY,
                                     .message = MAD_MESSAGE_EVENT,
                                     .request_id = request_id};
    mad_put_frame_header(bytes, &header);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
}
