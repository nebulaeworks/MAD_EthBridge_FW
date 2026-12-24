/**
 * @file
 * The frames bridges exchange: section 8 of the MAD Ethernet transport
 * specification. Everything on the wire is big-endian.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The EtherType of audio and control frames. */
#define MAD_ETHERTYPE 0x88B5

/** The protocol version this library speaks. */
#define MAD_PROTOCOL_VERSION 1

/** Bytes in an Ethernet header: destination, source and EtherType. */
#define MAD_ETHERNET_HEADER_SIZE 14

/** Bytes in the header that starts every control message. */
#define MAD_CONTROL_HEADER_SIZE 8

/** Bytes in a BRIDGE message, after the control header. */
#define MAD_BRIDGE_MESSAGE_SIZE 134

/** Bytes in a whole BRIDGE frame, without the checksum. */
#define MAD_BRIDGE_FRAME_SIZE                                                  \
    (MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE +                      \
     MAD_BRIDGE_MESSAGE_SIZE)

/** Leading bytes of a BRIDGE message that are the same in every version. */
#define MAD_SENDER_SIZE 8

/** The longest control frame, without the 4-byte checksum that the
 * Ethernet hardware adds. */
#define MAD_CONTROL_FRAME_MAX 508

/** Mixer inputs that have a gain and a pan. */
#define MAD_MIXER_INPUTS 15

/**
 * The TYPE field of a frame.
 */
typedef enum mad_frame_type {
    /** Audio. */
    MAD_FRAME_AUDIO = 1,

    /** A control request or announcement. */
    MAD_FRAME_REQUEST = 2,

    /** A reply to a control request. */
    MAD_FRAME_REPLY = 3
} mad_frame_type;

/**
 * The MESSAGE field of a control frame. Only the messages in use so far
 * are listed.
 */
typedef enum mad_message {
    /** What each bridge says about itself and its card. */
    MAD_MESSAGE_BRIDGE = 1
} mad_message;

/**
 * An Ethernet frame, taken apart.
 */
typedef struct mad_ethernet_frame {
    /** Who it is for. */
    mad_bridge_id destination;

    /** Who sent it. */
    mad_bridge_id source;

    /** What kind of payload it holds. */
    uint16_t ethertype;

    /** The payload, inside the frame that was read. */
    const uint8_t *payload;

    /** Bytes in the payload, including any Ethernet padding. */
    size_t payload_size;
} mad_ethernet_frame;

/**
 * The header of a control message.
 */
typedef struct mad_control_header {
    /** The protocol version it follows. */
    uint8_t version;

    /** A mad_frame_type. */
    uint8_t type;

    /** A mad_message. */
    uint8_t message;

    /** The outcome, in replies. */
    uint8_t result;

    /** Matches a reply to its request. */
    uint16_t request_id;

    /** Bytes that follow this header. */
    uint16_t length;
} mad_control_header;

/**
 * Who sent a BRIDGE message. Every version sends this part the same way.
 */
typedef struct mad_sender {
    /** The sender. */
    mad_bridge_id id;

    /** Whether it has a card. */
    bool has_card;

    /** Whether startup is complete, in the state it holds. */
    bool startup_complete;

    /** Whether the state it holds is new. */
    bool state_is_new;
} mad_sender;

/**
 * Names one version of the shared state. All zeros means no state.
 */
typedef struct mad_state_version {
    /** The coordinator's generation number. */
    uint32_t generation;

    /** Rises by 1 with each change. */
    uint32_t change;

    /** The coordinator that made it. */
    mad_bridge_id coordinator;
} mad_state_version;

/**
 * A card's identity registers. All 0 until the card has been identified.
 */
typedef struct mad_card_identity {
    /** The type of card. */
    uint16_t id;

    /** The contract version it follows. */
    uint16_t contract;

    /** Its capability flags. */
    uint16_t caps;

    /** The sample rates it supports. */
    uint16_t rates;

    /** How many inputs it has. */
    uint16_t input_count;
} mad_card_identity;

/**
 * What a bridge says it can do, whatever its card.
 */
typedef struct mad_bridge_abilities {
    /** Sample rates it supports, in the same format as a card's. */
    uint16_t rates;

    /** Inputs it provides, 0-15. */
    uint8_t inputs;

    /** Its smallest safe frame size, in base samples. */
    uint8_t safe_size;

    /** The smallest frame size it can attempt, in base samples. */
    uint8_t min_size;

    /** Extra frame lengths it buffers. */
    uint8_t receive_frames;

    /** Time from the last sample to the last bit sent, in microseconds. */
    uint16_t send_time_us;

    /** Time from the last bit arriving to being ready, in microseconds. */
    uint16_t receive_time_us;

    /** The longest delay it can give its inputs, in microseconds. */
    uint16_t max_delay_us;

    /** Whether cards can be plugged in while it runs. */
    bool hot_plug;

    /** Whether it supplies V_AUX. */
    bool aux_power;
} mad_bridge_abilities;

/**
 * The card settings that survive a restart, as their card registers hold
 * them.
 */
typedef struct mad_card_settings {
    /** 1 = enabled. */
    uint16_t enable;

    /** 1 = muted. */
    uint16_t mute;

    /** One bit per input. */
    uint16_t input_enable;

    /** Left gain. */
    uint16_t gain_left;

    /** Right gain. */
    uint16_t gain_right;

    /** Gain of each mixer input. 0 unless the card is a mixer. */
    uint16_t input_gain[MAD_MIXER_INPUTS];

    /** Pan of each mixer input. 0 unless the card is a mixer. */
    uint16_t input_pan[MAD_MIXER_INPUTS];
} mad_card_settings;

/**
 * Everything in a BRIDGE message.
 */
typedef struct mad_bridge_message {
    /** Who sent it. */
    mad_sender sender;

    /** The coordinator it follows, or none. */
    mad_bridge_id follows;

    /** Whether its clock is synchronised. */
    bool synchronised;

    /** Whether it has lost its card's settings. */
    bool settings_lost;

    /** The newest state it holds. */
    mad_state_version held;

    /** What its card is. */
    mad_card_identity card;

    /** What the bridge itself can do. */
    mad_bridge_abilities abilities;

    /** The card's STATUS register. */
    uint16_t status;

    /** Bit n is set for card fault reason n. */
    uint16_t faults;

    /** Changes whenever the card or the bridge restarts. */
    uint16_t restarts;

    /** The card's settings, all 0 if they are lost. */
    mad_card_settings settings;
} mad_bridge_message;

/**
 * Splits an Ethernet frame into its header and payload.
 *
 * @param bytes The frame, without its checksum.
 * @param size How many bytes it has.
 * @param frame Where to put the result, which points into bytes.
 * @return Whether it was long enough to be a frame.
 */
bool mad_read_ethernet(const uint8_t *bytes, size_t size,
                       mad_ethernet_frame *frame);

/**
 * Reads a control header, whatever its version.
 *
 * @param payload The payload of an Ethernet frame.
 * @param size How many bytes it has.
 * @param header Where to put the result.
 * @return Whether the payload holds a header and everything its LENGTH
 * promises.
 */
bool mad_read_control_header(const uint8_t *payload, size_t size,
                             mad_control_header *header);

/**
 * Reads the start of a BRIDGE message, whatever its version.
 *
 * @param body What follows the control header.
 * @param size How many bytes it has.
 * @param sender Where to put the result.
 * @return Whether the body was long enough.
 */
bool mad_read_sender(const uint8_t *body, size_t size, mad_sender *sender);

/**
 * Reads a whole BRIDGE message of this library's own version.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param message Where to put the result.
 * @return Whether size is right for a BRIDGE message.
 */
bool mad_read_bridge_message(const uint8_t *body, size_t size,
                             mad_bridge_message *message);

/**
 * Writes a whole Ethernet frame that sends a BRIDGE message to every
 * bridge.
 *
 * @param message What to send. The sender's ID is also the source address.
 * @param bytes Where to write it. Needs MAD_BRIDGE_FRAME_SIZE bytes.
 * @return How many bytes were written.
 */
size_t mad_write_bridge_frame(const mad_bridge_message *message,
                              uint8_t *bytes);

#ifdef __cplusplus
}
#endif
