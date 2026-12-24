#include "mad_bridge/wire.h"

#include <string.h>

#include "bytes.h"
#include "frame.h"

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
    BRIDGE_SETTINGS_LOST = 1 << 1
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
 * Writes the card settings.
 *
 * @param at Where to write them.
 * @param settings The settings.
 */
static void put_settings(uint8_t *at, const mad_card_settings *settings) {
    mad_put_u16(at, settings->enable);
    mad_put_u16(at + 2, settings->mute);
    mad_put_u16(at + 4, settings->input_enable);
    mad_put_u16(at + 6, settings->gain_left);
    mad_put_u16(at + 8, settings->gain_right);
    for (size_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        mad_put_u16(at + 10 + 2 * i, settings->input_gain[i]);
        mad_put_u16(at + 40 + 2 * i, settings->input_pan[i]);
    }
}

/**
 * Reads what put_settings() writes.
 *
 * @param at Where to read it.
 * @param settings Where to put the settings.
 */
static void get_settings(const uint8_t *at, mad_card_settings *settings) {
    settings->enable = mad_get_u16(at);
    settings->mute = mad_get_u16(at + 2);
    settings->input_enable = mad_get_u16(at + 4);
    settings->gain_left = mad_get_u16(at + 6);
    settings->gain_right = mad_get_u16(at + 8);
    for (size_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        settings->input_gain[i] = mad_get_u16(at + 10 + 2 * i);
        settings->input_pan[i] = mad_get_u16(at + 40 + 2 * i);
    }
}

/**
 *
 */
bool mad_state_version_equal(mad_state_version a, mad_state_version b) {
    return a.generation == b.generation && a.change == b.change &&
           mad_bridge_id_compare(a.coordinator, b.coordinator) == 0;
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
    message->held = mad_get_version(body + AT_HELD);
    mad_get_declared(body + AT_DECLARED, &message->card, &message->abilities);
    message->status = mad_get_u16(body + AT_STATUS);
    message->faults = mad_get_u16(body + AT_FAULTS);
    message->restarts = mad_get_u16(body + AT_RESTARTS);
    get_settings(body + AT_SETTINGS, &message->settings);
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
                  (message->settings_lost ? BRIDGE_SETTINGS_LOST : 0));
    mad_put_version(body + AT_HELD, &message->held);
    mad_put_declared(body + AT_DECLARED, &message->card, &message->abilities);
    mad_put_u16(body + AT_STATUS, message->status);
    mad_put_u16(body + AT_FAULTS, message->faults);
    mad_put_u16(body + AT_RESTARTS, message->restarts);
    put_settings(body + AT_SETTINGS, &message->settings);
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
