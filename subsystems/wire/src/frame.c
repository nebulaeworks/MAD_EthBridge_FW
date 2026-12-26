#include "wire/frame.h"

#include <string.h>

#include "wire/bytes.h"

/** Bits of the FEATURES field. */
enum feature_flag {
    /** Cards can be hot-plugged. */
    FEATURE_HOT_PLUG = 1 << 0,
    /** V_AUX is supplied. */
    FEATURE_AUX_POWER = 1 << 1
};

/**
 *
 */
const mad_bridge_id MAD_CONTROL_TO_ALL = {{0x03, 0x4D, 0x41, 0x44, 0x00, 0x00}};

/**
 *
 */
uint8_t *mad_put_frame_header(uint8_t *bytes, const mad_frame_header *header) {
    mad_put_id(bytes, header->to);
    mad_put_id(bytes + 6, header->from);
    mad_put_u16(bytes + 12, MAD_ETHERTYPE);

    uint8_t *control = bytes + MAD_ETHERNET_HEADER_SIZE;
    control[0] = MAD_PROTOCOL_VERSION;
    control[1] = (uint8_t)header->type;
    control[2] = (uint8_t)header->message;
    control[3] = header->result;
    mad_put_u16(control + 4, header->request_id);
    mad_put_u16(control + 6, header->length);
    return control + MAD_CONTROL_HEADER_SIZE;
}

/**
 *
 */
void mad_put_id(uint8_t *at, mad_bridge_id id) {
    memcpy(at, id.bytes, MAD_BRIDGE_ID_SIZE);
}

/**
 *
 */
mad_bridge_id mad_get_id(const uint8_t *at) {
    mad_bridge_id id;
    memcpy(id.bytes, at, MAD_BRIDGE_ID_SIZE);
    return id;
}

/**
 *
 */
void mad_put_version(uint8_t *at, const mad_state_version *version) {
    mad_put_u32(at, version->generation);
    mad_put_u32(at + 4, version->change);
    mad_put_id(at + 8, version->coordinator);
    mad_put_u16(at + 14, version->session);
}

/**
 *
 */
mad_state_version mad_get_version(const uint8_t *at) {
    mad_state_version version;
    version.generation = mad_get_u32(at);
    version.change = mad_get_u32(at + 4);
    version.coordinator = mad_get_id(at + 8);
    version.session = mad_get_u16(at + 14);
    return version;
}

/**
 *
 */
void mad_put_declared(uint8_t *at, const mad_card_identity *card,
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
    at[23] = abilities->capacity;
}

/**
 *
 */
void mad_get_declared(const uint8_t *at, mad_card_identity *card,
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
    abilities->capacity = at[23];
}

/**
 *
 */
void mad_put_settings(uint8_t *at, const mad_card_settings *settings) {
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
 *
 */
void mad_get_settings(const uint8_t *at, mad_card_settings *settings) {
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
