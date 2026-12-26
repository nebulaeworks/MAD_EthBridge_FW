/**
 * @file
 * Commands between bridges: those that a bridge sends and waits for replies
 * to, and those that it has received and must carry out once. Section 7 of
 * the transport specification has the rules.
 *
 * It only works on its own struct. What it needs to know of the bridge is
 * passed in, and what it finds out is returned.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "card/action.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Requests that a bridge remembers having replied to. If there are more in a
 * second, it forgets the oldest ones sooner. By then, nobody repeats those. */
constexpr size_t MAD_RECORDS_MAX = 32;

/**
 * The parts of a bridge that send commands. Each has one at a time.
 */
typedef enum mad_command_user : uint8_t {
    /** The coordinator, to set up cards. */
    MAD_USER_SETUP,

    /** The bridge's own controller. */
    MAD_USER_CONTROLLER,

    /** The bridge itself, to turn the system on. */
    MAD_USER_POWER,

    /** How many there are. */
    MAD_USER_COUNT
} mad_command_user;

/**
 * A COMMAND request that this bridge has made.
 */
typedef struct mad_command_request {
    /** Whether it is still going on. */
    bool active;

    /** Whether it has ended, and its user has not been told. */
    bool ended;

    /** The bridge that is to carry it out. */
    mad_bridge_id target;

    /** The command. */
    mad_command command;

    /** Its REQUEST_ID, which stays the same if it is repeated. */
    uint16_t id;

    /** How many times it has been sent. */
    uint8_t sent;

    /** When to send it again, or give up. */
    mad_instant due;

    /** What has come back, once it has ended. */
    mad_command_reply reply;
} mad_command_request;

/**
 * A COMMAND or EVENT request that this bridge has replied to, or will. It must
 * not carry out the same one twice.
 */
typedef struct mad_request_record {
    /** Whether this entry has ever been used. */
    bool in_use;

    /** Whether it is an EVENT. */
    bool is_event;

    /** Who made it. */
    mad_bridge_id source;

    /** Its REQUEST_ID. */
    uint16_t id;

    /** When it was last received. */
    mad_instant taken_at;

    /** Whether it is still being carried out. */
    bool is_pending;

    /** Whether the reply is still to be sent. */
    bool reply_due;

    /** What the reply says. */
    mad_command_reply reply;
} mad_request_record;

/**
 * The commands that a bridge has sent and received.
 */
typedef struct mad_commands {
    /** The commands it has sent, one for each mad_command_user. */
    mad_command_request requests[MAD_USER_COUNT];

    /** The commands and events it has received. */
    mad_request_record records[MAD_RECORDS_MAX];

    /** The REQUEST_ID to use next. */
    uint16_t next_id;

    /** Whether the network link is up. */
    bool link_up;
} mad_commands;

/**
 * Starts with nothing sent or received.
 *
 * @param commands The commands.
 * @param first_id Where REQUEST_IDs start, which is different each time.
 */
void mad_commands_start(mad_commands *commands, uint16_t first_id);

/**
 * Picks a REQUEST_ID that has not been used lately.
 *
 * @param commands The commands.
 * @return The number, which is never 0. That stands for a message that nobody
 * has asked for.
 */
[[nodiscard]] uint16_t mad_commands_next_id(mad_commands *commands);

/**
 * Says whether the network link is up. Without one, every command that is
 * going on ends, and the replies still to be sent are forgotten.
 *
 * @param commands The commands.
 * @param up Whether it is.
 */
void mad_commands_set_link(mad_commands *commands, bool up);

/**
 * Sends a command to another bridge, in place of any that the same user has
 * sent and that has not ended. Without a link, it fails at once.
 *
 * @param commands The commands.
 * @param now The current time.
 * @param user Which part of the bridge sends it.
 * @param target The other bridge.
 * @param command The command.
 */
void mad_commands_ask(mad_commands *commands, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command);

/**
 * Whether a user's command is still going on.
 *
 * @param commands The commands.
 * @param user Which part of the bridge has sent it.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_commands_is_active(const mad_commands *commands,
                                          mad_command_user user);

/**
 * Finds out whether a user's command has ended since this was last called.
 *
 * @param commands The commands.
 * @param user Which part of the bridge has sent it.
 * @return The command and its reply, or nullptr if it has not.
 */
[[nodiscard]] const mad_command_request *
mad_commands_take_ended(mad_commands *commands, mad_command_user user);

/**
 * Forgets the command that a user has sent.
 *
 * @param commands The commands.
 * @param user Which part of the bridge has sent it.
 */
void mad_commands_cancel(mad_commands *commands, mad_command_user user);

/**
 * Notes that a COMMAND or EVENT request has arrived. If it is a repeated one,
 * the same reply is sent again.
 *
 * @param commands The commands.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param place Where to put the place of its record, to reply with.
 * @return Whether it is new and has to be carried out.
 */
[[nodiscard]] bool mad_commands_take_request(mad_commands *commands,
                                             mad_instant now,
                                             mad_bridge_id source,
                                             const mad_control_header *header,
                                             uint8_t *place);

/**
 * Replies to a request that has been carried out, or has failed.
 *
 * @param commands The commands.
 * @param place The place of the request's record.
 * @param reply What to say.
 */
void mad_commands_reply(mad_commands *commands, uint8_t place,
                        const mad_command_reply *reply);

/**
 * Forgets a request that could not be carried out, as if it had been lost. Its
 * sender then repeats it.
 *
 * @param commands The commands.
 * @param place The place of the request's record.
 */
void mad_commands_forget(mad_commands *commands, uint8_t place);

/**
 * Takes a reply to a COMMAND request.
 *
 * @param commands The commands.
 * @param source Who replies.
 * @param header Its control header.
 * @param body What follows the header.
 */
void mad_commands_take_reply(mad_commands *commands, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/**
 * Notices commands that have had no reply.
 *
 * @param commands The commands.
 * @param now The current time.
 */
void mad_commands_poll(mad_commands *commands, mad_instant now);

/**
 * Finds the next command or reply to send.
 *
 * @param commands The commands.
 * @param own The bridge itself, which they come from.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_commands_send(mad_commands *commands, mad_bridge_id own,
                                     mad_instant now, mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param commands The commands.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_commands_next_poll(const mad_commands *commands);

#ifdef __cplusplus
}
#endif
