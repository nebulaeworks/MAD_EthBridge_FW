/**
 * @file
 * What a bridge remembers about its own card if that is a controller.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/host_registers.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a controller has selected, for the Host registers that depend on it.
 */
typedef struct mad_selection {
    /** Whether it has selected a card. */
    bool has_card;

    /** The card. It stays selected if it is removed. */
    mad_handle card;

    /** The card that receives a route. */
    mad_handle route_dest;

    /** The input on that card. */
    uint16_t route_input;

    /** The card that is to send. */
    mad_handle route_source;
} mad_selection;

/** Values that a controller has written and that may not have taken effect yet.
 * If there are more, its next command waits. */
constexpr size_t MAD_WRITTEN_MAX = 32;

/**
 * A value that a controller has written. It reads this one until the shared
 * state, or the card, has caught up.
 */
typedef struct mad_written {
    /** The card, or MAD_HOST_HANDLE. */
    mad_handle target;

    /** The register. */
    uint8_t address;

    /** Which card a Host register was about: the source for SIZE_REQUEST, the
     * destination for the others that depend on a route, or 0. */
    mad_handle about;

    /** The input on that card, or 0. */
    uint16_t input;

    /** The value. */
    uint16_t value;

    /** When it was written. */
    mad_instant since;

    /** Whether it took the place of another value that had not taken effect.
     * That one may show up first, so this one is kept for longer. */
    bool is_repeated;
} mad_written;

/**
 * The last route that a controller has applied.
 */
typedef struct mad_applied_route {
    /** What ROUTE_APPLY reads. */
    mad_route_progress progress;

    /** The card that receives. */
    mad_handle dest;

    /** The input on that card. */
    uint16_t input;

    /** The card that sends, or 0. */
    mad_handle source;

    /** When it was applied. */
    mad_instant since;
} mad_applied_route;

/**
 * What a bridge does about its controller's mailbox.
 */
typedef enum mad_mailbox_stage : uint8_t {
    /** It waits for a command. */
    MAD_MAILBOX_IDLE,

    /** It reads one. */
    MAD_MAILBOX_READ,

    /** It waits until the command has been carried out. */
    MAD_MAILBOX_WORK,

    /** It writes the values that the command has read. */
    MAD_MAILBOX_WRITE_DATA,

    /** It writes how the command went. */
    MAD_MAILBOX_WRITE_RESULT,

    /** It says that the command is complete. */
    MAD_MAILBOX_WRITE_STATUS
} mad_mailbox_stage;

/**
 * What a bridge remembers about its own card if that is a controller.
 */
typedef struct mad_controller {
    /** Whether the card is a controller that runs. */
    bool is_active;

    /** The card's restart count. If it changes, everything here starts again
     * from nothing. */
    uint16_t restarts;

    /** What it does about the mailbox. */
    mad_mailbox_stage stage;

    /** Whether the card has been asked for what that stage needs. */
    bool is_asked;

    /** Whether there may be a command to read. */
    bool has_command;

    /** The command that is being carried out. */
    mad_command command;

    /** How it went. */
    mad_command_reply reply;

    /** What the controller has selected. */
    mad_selection selection;

    /** The last route that it has applied. */
    mad_applied_route applied;

    /** How many entries in written are in use. */
    uint8_t written_count;

    /** What it has written, and what may not have taken effect yet. */
    mad_written written[MAD_WRITTEN_MAX];

    /** The state that was held when those were last compared with it. */
    mad_state_version compared;

    /** Whether that state was still waiting to be applied. */
    bool was_waiting;
} mad_controller;

#ifdef __cplusplus
}
#endif
