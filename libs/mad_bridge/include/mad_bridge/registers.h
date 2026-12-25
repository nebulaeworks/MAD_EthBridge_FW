/**
 * @file
 * The card registers in use so far, from section 7 of the MAD card
 * contract.
 */

#pragma once

#include <stdint.h>

/** Registers in the block that holds a card's identity and STATUS. */
constexpr uint8_t MAD_COMMON_REGISTERS = 16;

/** The contract major version this library supports. */
constexpr uint16_t MAD_CONTRACT_MAJOR = 2;

/** Builds a register's version number from its three parts. */
#define MAD_VERSION_CODE(major, minor, patch)                                  \
    (((major) << 11) | ((minor) << 6) | (patch))

/**
 * Addresses of the common registers.
 */
typedef enum mad_register : uint8_t {
    /** Card type. */
    MAD_REG_ID = 0x00,

    /** Firmware version. */
    MAD_REG_VERSION = 0x02,

    /** Live state, see mad_status_bit. */
    MAD_REG_STATUS = 0x04,

    /** Enable, mute, reset and shutdown, see mad_control_bit. */
    MAD_REG_CONTROL = 0x06,

    /** Left gain. */
    MAD_REG_GAIN_L = 0x08,

    /** Right gain. */
    MAD_REG_GAIN_R = 0x0A,

    /** The mute that controllers use. */
    MAD_REG_MUTE = 0x0C,

    /** Sample rate, in units of 100 Hz. */
    MAD_REG_RATE = 0x0E,

    /** Capability flags, see mad_cap_bit. */
    MAD_REG_CAPS = 0x10,

    /** Supported rates. */
    MAD_REG_RATES = 0x12,

    /** Inputs to use. */
    MAD_REG_INPUT_ENABLE = 0x14,

    /** Card-specific error code. */
    MAD_REG_ERROR = 0x16,

    /** Latched events, write 1 to clear. */
    MAD_REG_INT_FLAGS = 0x18,

    /** Events that assert INT_N. */
    MAD_REG_INT_ENABLE = 0x1A,

    /** Contract version. */
    MAD_REG_CONTRACT = 0x1C,

    /** Audio inputs. */
    MAD_REG_INPUT_COUNT = 0x1E,

    /** Gain of mixer input 1. The others follow it. */
    MAD_REG_INPUT_GAIN_1 = 0x22,

    /** Pan of mixer input 1. The others follow it. */
    MAD_REG_INPUT_PAN_1 = 0x40,

    /** State of the mailbox, see mad_mailbox_status. The rest of the command
     * follows it. */
    MAD_REG_MBOX_STATUS = 0x80,

    /** Handle that the command is for. */
    MAD_REG_MBOX_TARGET = 0x82,

    /** First register of the command. */
    MAD_REG_MBOX_REG = 0x84,

    /** How many values the command has. */
    MAD_REG_MBOX_LENGTH = 0x86,

    /** Whether the command writes or reads, see mad_opcode. */
    MAD_REG_MBOX_OPCODE = 0x88,

    /** How the command went, see mad_result. */
    MAD_REG_MBOX_RESULT = 0x8A,

    /** What has happened, see mad_event_type. The card that it is about and the
     * details follow it. */
    MAD_REG_EVENT_TYPE = 0x90,

    /** The first value to write, or that has been read. The others follow
     * it. */
    MAD_REG_MBOX_DATA_1 = 0xA0
} mad_register;

/** Registers in the block that holds a whole mailbox command. */
constexpr uint8_t MAD_MAILBOX_REGISTERS =
    (MAD_REG_MBOX_DATA_1 - MAD_REG_MBOX_STATUS) / 2 + 16;

/**
 * What MBOX_STATUS can hold.
 */
typedef enum mad_mailbox_status : uint16_t {
    /** There is no command. */
    MAD_MAILBOX_EMPTY = 0,

    /** A command is waiting to be carried out. */
    MAD_MAILBOX_PENDING = 1,

    /** It has been carried out, or has failed. */
    MAD_MAILBOX_COMPLETE = 2
} mad_mailbox_status;

/**
 * Bits of STATUS.
 */
typedef enum mad_status_bit : uint16_t {
    /** Able to process audio once it has clocks. */
    MAD_STATUS_READY = 1 << 0,

    /** Locked to the connector clocks. */
    MAD_STATUS_CLOCK_LOCK = 1 << 1,

    /** Audio present. */
    MAD_STATUS_SIGNAL = 1 << 2,

    /** Clipping now. */
    MAD_STATUS_CLIP = 1 << 3,

    /** RATE is set to one the card does not support. */
    MAD_STATUS_BAD_RATE = 1 << 6,

    /** Safe to remove power. */
    MAD_STATUS_SHUTDOWN_OK = 1 << 7
} mad_status_bit;

/**
 * Bits of CONTROL.
 */
typedef enum mad_control_bit : uint16_t {
    /** Process audio. */
    MAD_CONTROL_ENABLE = 1 << 0,

    /** The Host's own mute. */
    MAD_CONTROL_MUTE = 1 << 1,

    /** Restart the card. */
    MAD_CONTROL_RESET = 1 << 2,

    /** Prepare for power-off. */
    MAD_CONTROL_SHUTDOWN = 1 << 3
} mad_control_bit;

/**
 * Bits of CAPS that change how a card is treated.
 */
typedef enum mad_cap_bit : uint16_t {
    /** Produces a stream. */
    MAD_CAP_AUDIO_SOURCE = 1 << 0,

    /** Receives streams. */
    MAD_CAP_AUDIO_SINK = 1 << 1,

    /** Mixes its inputs. */
    MAD_CAP_MIXER = 1 << 2,

    /** Has a mailbox. */
    MAD_CAP_HID = 1 << 10,

    /** Makes its output from its inputs, such as an effects card. */
    MAD_CAP_PROCESSOR = 1 << 14
} mad_cap_bit;

/** Any of these makes a card an audio card, which needs clocks. */
constexpr uint16_t MAD_CAPS_AUDIO =
    MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK | MAD_CAP_MIXER;

/**
 * Bits of INT_FLAGS and INT_ENABLE.
 */
typedef enum mad_interrupt_bit : uint16_t {
    /** Became READY. */
    MAD_INT_READY = 1 << 0,

    /** CLOCK_LOCK changed. */
    MAD_INT_CLOCK_LOCK = 1 << 1,

    /** Error occurred. */
    MAD_INT_ERROR = 1 << 4,

    /** BAD_RATE changed. */
    MAD_INT_BAD_RATE = 1 << 5,

    /** Mailbox command waiting. */
    MAD_INT_MAILBOX = 1 << 6
} mad_interrupt_bit;

/**
 * Bits of RATES. The specification numbers the 44.1 kHz family from bit 0
 * and the 48 kHz family from bit 4.
 */
typedef enum mad_rate_bit : uint16_t {
    /** 44.1 kHz. */
    MAD_RATE_44100 = 1 << 0,

    /** 88.2 kHz. */
    MAD_RATE_88200 = 1 << 1,

    /** 176.4 kHz. */
    MAD_RATE_176400 = 1 << 2,

    /** 352.8 kHz. */
    MAD_RATE_352800 = 1 << 3,

    /** 48 kHz. */
    MAD_RATE_48000 = 1 << 4,

    /** 96 kHz. */
    MAD_RATE_96000 = 1 << 5,

    /** 192 kHz. */
    MAD_RATE_192000 = 1 << 6,

    /** 384 kHz. */
    MAD_RATE_384000 = 1 << 7
} mad_rate_bit;

/**
 * Reasons for a card fault.
 */
typedef enum mad_fault : uint8_t {
    /** The card does not answer. */
    MAD_FAULT_NO_ANSWER = 1,

    /** The card did not become READY in time. */
    MAD_FAULT_NOT_READY = 2,

    /** The card did not lock to its clocks in time. */
    MAD_FAULT_NO_CLOCK_LOCK = 3,

    /** The contract or transport version is not supported. */
    MAD_FAULT_VERSION = 4,

    /** An input is not receiving its stream. */
    MAD_FAULT_NO_STREAM = 5,

    /** The power at the card's slot has failed. */
    MAD_FAULT_POWER = 6
} mad_fault;
