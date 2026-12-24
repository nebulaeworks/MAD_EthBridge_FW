/**
 * @file
 * The pieces that several control messages have in common.
 */

#pragma once

#include <stdint.h>

#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

/** The address every bridge listens to for control messages. */
extern const mad_bridge_id MAD_CONTROL_TO_ALL;

/**
 * Where a control frame goes, and what kind it is.
 */
typedef struct mad_frame_header {
    /** Who it is for. */
    mad_bridge_id to;

    /** Who sends it. */
    mad_bridge_id from;

    /** Whether it is a request, which includes announcements, or a reply. */
    mad_frame_type type;

    /** Which message it holds. */
    mad_message message;

    /** The outcome, in replies. */
    uint8_t result;

    /** Matches a reply to its request. 0 in announcements. */
    uint16_t request_id;

    /** Bytes in the message, after the control header. */
    uint16_t length;
} mad_frame_header;

/**
 * Writes the Ethernet and control headers of a frame.
 *
 * @param bytes Where the frame starts.
 * @param header What to write.
 * @return Where the message itself starts.
 */
uint8_t *mad_put_frame_header(uint8_t *bytes, const mad_frame_header *header);

/**
 * Writes a bridge ID.
 *
 * @param at Where to write it.
 * @param id The ID.
 */
void mad_put_id(uint8_t *at, mad_bridge_id id);

/**
 * Reads a bridge ID.
 *
 * @param at Where to read it.
 * @return The ID.
 */
[[nodiscard]] mad_bridge_id mad_get_id(const uint8_t *at);

/** Bytes in a state version. */
constexpr size_t MAD_VERSION_SIZE = 16;

/**
 * Writes a state version, which takes MAD_VERSION_SIZE bytes.
 *
 * @param at Where to write it.
 * @param version The version.
 */
void mad_put_version(uint8_t *at, const mad_state_version *version);

/**
 * Reads a state version.
 *
 * @param at Where to read it.
 * @return The version.
 */
[[nodiscard]] mad_state_version mad_get_version(const uint8_t *at);

/** Bytes in the declared values. */
constexpr size_t MAD_DECLARED_SIZE = 24;

/**
 * Writes the declared values: the card's identity, then the bridge's
 * abilities. They take MAD_DECLARED_SIZE bytes.
 *
 * @param at Where to write them.
 * @param card The card's identity.
 * @param abilities The bridge's abilities.
 */
void mad_put_declared(uint8_t *at, const mad_card_identity *card,
                      const mad_bridge_abilities *abilities);

/**
 * Reads what mad_put_declared() writes.
 *
 * @param at Where to read it.
 * @param card Where to put the card's identity.
 * @param abilities Where to put the bridge's abilities.
 */
void mad_get_declared(const uint8_t *at, mad_card_identity *card,
                      mad_bridge_abilities *abilities);

/** Bytes in the card settings. */
constexpr size_t MAD_SETTINGS_SIZE = 70;

/**
 * Writes the card settings, which take MAD_SETTINGS_SIZE bytes.
 *
 * @param at Where to write them.
 * @param settings The settings.
 */
void mad_put_settings(uint8_t *at, const mad_card_settings *settings);

/**
 * Reads what mad_put_settings() writes.
 *
 * @param at Where to read it.
 * @param settings Where to put the settings.
 */
void mad_get_settings(const uint8_t *at, mad_card_settings *settings);
