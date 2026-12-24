#include "mad_bridge/wire.h"

#include <string.h>

#include "bytes.h"

/** The address every bridge listens to for control messages. */
static const mad_bridge_id CONTROL_TO_ALL = {
    {0x03, 0x4D, 0x41, 0x44, 0x00, 0x00}};

/** Where each field of a BRIDGE message starts. */
enum bridge_offset {
    /** Sender. */
    AT_SENDER = 0,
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

/** Bits of the FLAGS field. */
enum sender_flag {
    /** The bridge has a card. */
    SENDER_HAS_CARD = 1 << 0,
    /** Startup is complete. */
    SENDER_STARTUP_COMPLETE = 1 << 1,
    /** The state it holds is new. */
    SENDER_STATE_IS_NEW = 1 << 2
};

/** Bits of the BRIDGE_FLAGS field. */
enum bridge_flag {
    /** The clock is synchronised. */
    BRIDGE_SYNCHRONISED = 1 << 0,
    /** The card's settings are lost. */
    BRIDGE_SETTINGS_LOST = 1 << 1
};

/** Bits of the FEATURES field. */
enum feature_flag {
    /** Cards can be hot-plugged. */
    FEATURE_HOT_PLUG = 1 << 0,
    /** V_AUX is supplied. */
    FEATURE_AUX_POWER = 1 << 1
};

/**
 * Writes a bridge ID.
 *
 * @param at Where to write it.
 * @param id The ID.
 */
static void put_id(uint8_t *at, mad_bridge_id id) {
    memcpy(at, id.bytes, MAD_BRIDGE_ID_SIZE);
}

/**
 * Reads a bridge ID.
 *
 * @param at Where to read it.
 * @return The ID.
 */
static mad_bridge_id get_id(const uint8_t *at) {
    mad_bridge_id id;
    memcpy(id.bytes, at, MAD_BRIDGE_ID_SIZE);
    return id;
}

/**
 * Writes the declared values: the card's identity, then the bridge's
 * abilities.
 *
 * @param at Where to write them.
 * @param card The card's identity.
 * @param abilities The bridge's abilities.
 */
static void put_declared(uint8_t *at, const mad_card_identity *card,
                         const mad_bridge_abilities *abilities) {
    mad_put_u16(at, card->id);
    mad_put_u16(at + 2, card->contract);
    mad_put_u16(at + 4, card->caps);
    mad_put_u16(at + 6, card->rates);
    mad_put_u16(at + 8, card->input_count);
    mad_put_u16(at + 10, abilities->rates);
    at[12] = abilities->inputs;
    at[13] = abilities->safe_size;
    at[14] = abilities->min_size;
    at[15] = abilities->receive_frames;
    mad_put_u16(at + 16, abilities->send_time_us);
    mad_put_u16(at + 18, abilities->receive_time_us);
    mad_put_u16(at + 20, abilities->max_delay_us);
    at[22] = (uint8_t)((abilities->hot_plug ? FEATURE_HOT_PLUG : 0) |
                       (abilities->aux_power ? FEATURE_AUX_POWER : 0));
}

/**
 * Reads what put_declared() writes.
 *
 * @param at Where to read it.
 * @param card Where to put the card's identity.
 * @param abilities Where to put the bridge's abilities.
 */
static void get_declared(const uint8_t *at, mad_card_identity *card,
                         mad_bridge_abilities *abilities) {
    card->id = mad_get_u16(at);
    card->contract = mad_get_u16(at + 2);
    card->caps = mad_get_u16(at + 4);
    card->rates = mad_get_u16(at + 6);
    card->input_count = mad_get_u16(at + 8);
    abilities->rates = mad_get_u16(at + 10);
    abilities->inputs = at[12];
    abilities->safe_size = at[13];
    abilities->min_size = at[14];
    abilities->receive_frames = at[15];
    abilities->send_time_us = mad_get_u16(at + 16);
    abilities->receive_time_us = mad_get_u16(at + 18);
    abilities->max_delay_us = mad_get_u16(at + 20);
    abilities->hot_plug = (at[22] & FEATURE_HOT_PLUG) != 0;
    abilities->aux_power = (at[22] & FEATURE_AUX_POWER) != 0;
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
bool mad_read_ethernet(const uint8_t *bytes, size_t size,
                       mad_ethernet_frame *frame) {
    if (size < MAD_ETHERNET_HEADER_SIZE) {
        return false;
    }
    frame->destination = get_id(bytes);
    frame->source = get_id(bytes + 6);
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
    sender->id = get_id(body);
    sender->has_card = (body[6] & SENDER_HAS_CARD) != 0;
    sender->startup_complete = (body[6] & SENDER_STARTUP_COMPLETE) != 0;
    sender->state_is_new = (body[6] & SENDER_STATE_IS_NEW) != 0;
    return true;
}

/**
 *
 */
bool mad_read_bridge_message(const uint8_t *body, size_t size,
                             mad_bridge_message *message) {
    if (size != MAD_BRIDGE_MESSAGE_SIZE ||
        !mad_read_sender(body + AT_SENDER, size, &message->sender)) {
        return false;
    }
    message->follows = get_id(body + AT_FOLLOWS);
    message->synchronised = (body[AT_BRIDGE_FLAGS] & BRIDGE_SYNCHRONISED) != 0;
    message->settings_lost =
        (body[AT_BRIDGE_FLAGS] & BRIDGE_SETTINGS_LOST) != 0;
    message->held.generation = mad_get_u32(body + AT_HELD);
    message->held.change = mad_get_u32(body + AT_HELD + 4);
    message->held.coordinator = get_id(body + AT_HELD + 8);
    get_declared(body + AT_DECLARED, &message->card, &message->abilities);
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

    put_id(bytes, CONTROL_TO_ALL);
    put_id(bytes + 6, message->sender.id);
    mad_put_u16(bytes + 12, MAD_ETHERTYPE);

    uint8_t *header = bytes + MAD_ETHERNET_HEADER_SIZE;
    header[0] = MAD_PROTOCOL_VERSION;
    header[1] = MAD_FRAME_REQUEST;
    header[2] = MAD_MESSAGE_BRIDGE;
    mad_put_u16(header + 6, MAD_BRIDGE_MESSAGE_SIZE);

    uint8_t *body = header + MAD_CONTROL_HEADER_SIZE;
    const mad_sender *sender = &message->sender;
    put_id(body + AT_SENDER, sender->id);
    body[AT_SENDER + 6] =
        (uint8_t)((sender->has_card ? SENDER_HAS_CARD : 0) |
                  (sender->startup_complete ? SENDER_STARTUP_COMPLETE : 0) |
                  (sender->state_is_new ? SENDER_STATE_IS_NEW : 0));
    put_id(body + AT_FOLLOWS, message->follows);
    body[AT_BRIDGE_FLAGS] =
        (uint8_t)((message->synchronised ? BRIDGE_SYNCHRONISED : 0) |
                  (message->settings_lost ? BRIDGE_SETTINGS_LOST : 0));
    mad_put_u32(body + AT_HELD, message->held.generation);
    mad_put_u32(body + AT_HELD + 4, message->held.change);
    put_id(body + AT_HELD + 8, message->held.coordinator);
    put_declared(body + AT_DECLARED, &message->card, &message->abilities);
    mad_put_u16(body + AT_STATUS, message->status);
    mad_put_u16(body + AT_FAULTS, message->faults);
    mad_put_u16(body + AT_RESTARTS, message->restarts);
    put_settings(body + AT_SETTINGS, &message->settings);
    return MAD_BRIDGE_FRAME_SIZE;
}
