/**
 * @file
 * The frames bridges exchange: section 8 of the MAD Ethernet transport
 * specification. Everything on the wire is big-endian.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The EtherType of audio and control frames. */
constexpr uint16_t MAD_ETHERTYPE = 0x88B5;

/** The protocol version this library speaks. */
constexpr uint8_t MAD_PROTOCOL_VERSION = 1;

/** Bytes in an Ethernet header: destination, source and EtherType. */
constexpr size_t MAD_ETHERNET_HEADER_SIZE = 14;

/** Bytes in the header that starts every control message. */
constexpr size_t MAD_CONTROL_HEADER_SIZE = 8;

/** Bytes in a BRIDGE message, after the control header. */
constexpr size_t MAD_BRIDGE_MESSAGE_SIZE = 134;

/** Bytes in a whole BRIDGE frame, without the checksum. */
constexpr size_t MAD_BRIDGE_FRAME_SIZE = MAD_ETHERNET_HEADER_SIZE +
                                         MAD_CONTROL_HEADER_SIZE +
                                         MAD_BRIDGE_MESSAGE_SIZE;

/** Bytes in a COORDINATOR message, after the control header. */
constexpr size_t MAD_COORDINATOR_MESSAGE_SIZE = 28;

/** Leading bytes of a BRIDGE or COORDINATOR message that are the same in
 * every version. */
constexpr size_t MAD_SENDER_SIZE = 8;

/** The longest control frame, without the 4-byte checksum that the
 * Ethernet hardware adds. */
constexpr size_t MAD_CONTROL_FRAME_MAX = 508;

/** Mixer inputs that have a gain and a pan. */
constexpr size_t MAD_MIXER_INPUTS = 15;

/** Registers that can be written in one transfer. */
constexpr size_t MAD_VALUES_MAX = 16;

/**
 * The TYPE field of a frame.
 */
typedef enum mad_frame_type : uint8_t {
    /** Audio. */
    MAD_FRAME_AUDIO = 1,

    /** A control request or announcement. */
    MAD_FRAME_REQUEST = 2,

    /** A reply to a control request. */
    MAD_FRAME_REPLY = 3
} mad_frame_type;

/**
 * The MESSAGE field of a control frame.
 */
typedef enum mad_message : uint8_t {
    /** What each bridge says about itself and its card. */
    MAD_MESSAGE_BRIDGE = 1,

    /** What the coordinator says about itself. */
    MAD_MESSAGE_COORDINATOR = 2,

    /** A new shared state. */
    MAD_MESSAGE_STATE = 3,

    /** A request for the shared state, and its reply. */
    MAD_MESSAGE_GET_STATE = 4,

    /** A request to write or read registers, and its reply. */
    MAD_MESSAGE_COMMAND = 5,

    /** Something that a card wants controllers to know, and its reply. */
    MAD_MESSAGE_EVENT = 6,

    /** How the inputs of a card are doing. */
    MAD_MESSAGE_REPORT = 7
} mad_message;

/**
 * The RESULT field of a reply, which is also what MBOX_RESULT holds. A bus
 * error counts as no answer here, because bridges can't tell them apart.
 */
typedef enum mad_result : uint8_t {
    /** The request was carried out, or will be. */
    MAD_RESULT_SUCCESS = 0,

    /** Whoever has to carry it out can't be reached. */
    MAD_RESULT_NO_ANSWER = 1,

    /** The card that it is for is not there. */
    MAD_RESULT_UNKNOWN_TARGET = 3,

    /** The request was wrong, or was refused. */
    MAD_RESULT_REFUSED = 4
} mad_result;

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
 * Who sent a BRIDGE or COORDINATOR message. Every version sends this part
 * the same way.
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

    /** Whether the state it holds is chosen. Never set for a new one. */
    bool state_is_chosen;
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

    /** A number that the coordinator chose when it started. Without it, a
     * coordinator that restarts could use the same version again for a
     * different state. */
    uint16_t session;
} mad_state_version;

/**
 * Whether two versions name the same state.
 *
 * @param a The first version.
 * @param b The second version.
 * @return Whether they are equal.
 */
[[nodiscard]] bool mad_state_version_equal(mad_state_version a,
                                           mad_state_version b);

/**
 * Whether a version is the all-zero one that means no state.
 *
 * @param version The version to check.
 * @return Whether it names no state.
 */
[[nodiscard]] bool mad_state_version_is_none(mad_state_version version);

/**
 * The generation number after a given one. After the largest number comes 1,
 * because 0 means that there is no state.
 *
 * @param generation The number to start from, or 0 for the first one.
 * @return The next number, never 0.
 */
[[nodiscard]] uint32_t mad_generation_after(uint32_t generation);

/**
 * Whether one generation number is higher than another: whether counting up
 * from the other, back through 1 if necessary, reaches it in fewer than 2^31
 * steps. Every number is higher than 0.
 *
 * @param a The first number.
 * @param b The second number.
 * @return Whether a is higher than b.
 */
[[nodiscard]] bool mad_generation_higher(uint32_t a, uint32_t b);

/**
 * Whether one version is newer than another: a higher generation, or the
 * same one with a higher change number.
 *
 * @param a The first version.
 * @param b The second version.
 * @return Whether a is newer than b.
 */
[[nodiscard]] bool mad_state_version_newer(mad_state_version a,
                                           mad_state_version b);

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

    /** How large a system it can be part of, 1-45. */
    uint8_t capacity;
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

    /** Whether nobody has changed the card's volume, mute or mixer settings.
     * Never set if they are lost. */
    bool settings_untouched;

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
 * Everything in a COORDINATOR message.
 */
typedef struct mad_coordinator_message {
    /** Who sent it. */
    mad_sender sender;

    /** The newest state it holds. */
    mad_state_version held;

    /** How many bridges follow it, including itself. */
    uint16_t followers;
} mad_coordinator_message;

/**
 * Splits an Ethernet frame into its header and payload.
 *
 * @param bytes The frame, without its checksum.
 * @param size How many bytes it has.
 * @param frame Where to put the result, which points into bytes.
 * @return Whether it was long enough to be a frame.
 */
[[nodiscard]] bool mad_read_ethernet(const uint8_t *bytes, size_t size,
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
[[nodiscard]] bool mad_read_control_header(const uint8_t *payload, size_t size,
                                           mad_control_header *header);

/**
 * Reads the start of a BRIDGE or COORDINATOR message, whatever its version.
 *
 * @param body What follows the control header.
 * @param size How many bytes it has.
 * @param sender Where to put the result.
 * @return Whether the body was long enough.
 */
[[nodiscard]] bool mad_read_sender(const uint8_t *body, size_t size,
                                   mad_sender *sender);

/**
 * Reads a whole BRIDGE message of this library's own version.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param message Where to put the result.
 * @return Whether size is right for a BRIDGE message.
 */
[[nodiscard]] bool mad_read_bridge_message(const uint8_t *body, size_t size,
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

/**
 * Reads a whole COORDINATOR message of this library's own version.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param message Where to put the result.
 * @return Whether size is right for a COORDINATOR message.
 */
[[nodiscard]] bool
mad_read_coordinator_message(const uint8_t *body, size_t size,
                             mad_coordinator_message *message);

/**
 * Writes a whole Ethernet frame that sends a COORDINATOR message to every
 * bridge.
 *
 * @param message What to send. The sender's ID is also the source address.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_coordinator_frame(const mad_coordinator_message *message,
                                   uint8_t *bytes);

/**
 * Writes a whole Ethernet frame that asks a bridge for its shared state.
 *
 * @param from The bridge that asks.
 * @param to The bridge to ask.
 * @param request_id Identifies the reply.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_get_state_frame(mad_bridge_id from, mad_bridge_id to,
                                 uint16_t request_id, uint8_t *bytes);

/**
 * What a COMMAND message does.
 */
typedef enum mad_opcode : uint8_t {
    /** Writes registers. */
    MAD_OPCODE_WRITE = 0,

    /** Reads registers. */
    MAD_OPCODE_READ = 1
} mad_opcode;

/**
 * A COMMAND message: a request to write or read registers.
 */
typedef struct mad_command {
    /** The controller that it comes from, or 0 if a bridge made it itself. */
    mad_handle controller;

    /** The card whose registers they are, or MAD_HOST_HANDLE. */
    mad_handle target;

    /** The first register. */
    uint8_t address;

    /** Whether to write or to read. */
    mad_opcode opcode;

    /** How many registers, up to MAD_VALUES_MAX. */
    uint8_t count;

    /** The controller's selected destination. */
    uint16_t route_dest;

    /** The controller's selected input. */
    uint16_t route_input;

    /** The controller's selected source. */
    uint16_t route_source;

    /** What to write. */
    uint16_t values[MAD_VALUES_MAX];
} mad_command;

/**
 * Reads a whole COMMAND request.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param command Where to put the result.
 * @return Whether it is a command, and size is right for it.
 */
[[nodiscard]] bool mad_read_command(const uint8_t *body, size_t size,
                                    mad_command *command);

/**
 * Writes a whole Ethernet frame that sends a COMMAND to a bridge.
 *
 * @param command The command.
 * @param from The bridge that sends it.
 * @param to The bridge that is to carry it out.
 * @param request_id Identifies the reply.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_command_frame(const mad_command *command, mad_bridge_id from,
                               mad_bridge_id to, uint16_t request_id,
                               uint8_t *bytes);

/**
 * What comes back after a COMMAND.
 */
typedef struct mad_command_reply {
    /** How it went. */
    mad_result result;

    /** How many registers were read. 0 after a write, or if it failed. */
    uint8_t count;

    /** What was read. */
    uint16_t values[MAD_VALUES_MAX];
} mad_command_reply;

/**
 * Reads a whole reply to a COMMAND.
 *
 * @param header Its control header.
 * @param body What follows that.
 * @param reply Where to put the result.
 * @return Whether it is a possible reply.
 */
[[nodiscard]] bool mad_read_command_reply(const mad_control_header *header,
                                          const uint8_t *body,
                                          mad_command_reply *reply);

/**
 * Writes a whole Ethernet frame that replies to a COMMAND.
 *
 * @param reply What to say.
 * @param from The bridge that replies.
 * @param to The bridge that sent the command.
 * @param request_id Which request it replies to.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_command_reply_frame(const mad_command_reply *reply,
                                     mad_bridge_id from, mad_bridge_id to,
                                     uint16_t request_id, uint8_t *bytes);

/**
 * An EVENT message: a card has raised an interrupt.
 */
typedef struct mad_card_event {
    /** The card. */
    mad_handle card;

    /** Its INT_FLAGS. */
    uint16_t flags;
} mad_card_event;

/**
 * Reads a whole EVENT request.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param event Where to put the result.
 * @return Whether size is right for it.
 */
[[nodiscard]] bool mad_read_event(const uint8_t *body, size_t size,
                                  mad_card_event *event);

/**
 * Writes a whole Ethernet frame that sends an EVENT to a bridge.
 *
 * @param event The event.
 * @param from The bridge that sends it.
 * @param to The bridge whose controller is to be told.
 * @param request_id Identifies the reply.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_event_frame(const mad_card_event *event, mad_bridge_id from,
                             mad_bridge_id to, uint16_t request_id,
                             uint8_t *bytes);

/**
 * Writes a whole Ethernet frame that says an EVENT has arrived.
 *
 * @param from The bridge that replies.
 * @param to The bridge that sent the event.
 * @param request_id Which request it replies to.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_event_reply_frame(mad_bridge_id from, mad_bridge_id to,
                                   uint16_t request_id, uint8_t *bytes);

#ifdef __cplusplus
}
#endif
