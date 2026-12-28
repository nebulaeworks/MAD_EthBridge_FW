/**
 * @file
 * Commands that write or read the registers of a card, and how they go. How a
 * command gets to the bridge that carries it out is up to the transport.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Registers that can be written in one transfer. */
constexpr size_t MAD_VALUES_MAX = 16;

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
 * What a command does.
 */
typedef enum mad_opcode : uint8_t {
    /** Writes registers. */
    MAD_OPCODE_WRITE = 0,

    /** Reads registers. */
    MAD_OPCODE_READ = 1
} mad_opcode;

/**
 * A request to write or read registers.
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
 * What comes back after a command.
 */
typedef struct mad_command_reply {
    /** How it went. */
    mad_result result;

    /** How many registers were read. 0 after a write, or if it failed. */
    uint8_t count;

    /** What was read. */
    uint16_t values[MAD_VALUES_MAX];
} mad_command_reply;

#ifdef __cplusplus
}
#endif
