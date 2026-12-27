/**
 * @file
 * Requests between bridges, which are COMMAND and EVENT messages: those that a
 * bridge sends and waits for replies to, and those that it has received and
 * must carry out once. Section 7 of the transport specification has the rules.
 *
 * It only works on its own struct. What it needs to know of the bridge is
 * passed in, and what it finds out is returned.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "peers/peers.h"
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
 * The interrupts of a bridge's own card, on their way to the controller of one
 * other bridge. An entry is free when it is not active and nothing waits.
 */
typedef struct mad_event_delivery {
    /** The bridge whose controller it is for. */
    mad_bridge_id bridge;

    /** What to send next. Its flags are 0 if there is nothing. */
    mad_card_event waiting;

    /** Whether an EVENT message has been sent, or is about to be, that has not
     * been replied to. */
    bool is_active;

    /** What that one says. */
    mad_card_event event;

    /** Its REQUEST_ID, which stays the same if it is repeated. */
    uint16_t id;

    /** How many times it has been sent. */
    uint8_t sent;

    /** When to send it again, or give up. */
    mad_instant due;
} mad_event_delivery;

/**
 * The requests that a bridge has sent and received.
 */
typedef struct mad_requests {
    /** The commands it has sent, one for each mad_command_user. */
    mad_command_request asked[MAD_USER_COUNT];

    /** The events it is sending, one entry for each bridge that it has events
     * for. */
    mad_event_delivery deliveries[MAD_PEERS_MAX];

    /** The commands and events it has received. */
    mad_request_record records[MAD_RECORDS_MAX];

    /** The REQUEST_ID to use next. */
    uint16_t next_id;

    /** Whether the network link is up. */
    bool link_up;
} mad_requests;

/**
 * Starts with nothing sent or received.
 *
 * @param requests The requests.
 * @param first_id Where REQUEST_IDs start, which is different each time.
 */
void mad_requests_start(mad_requests *requests, uint16_t first_id);

/**
 * Picks a REQUEST_ID that has not been used lately.
 *
 * @param requests The requests.
 * @return The number, which is never 0. That stands for a message that nobody
 * has asked for.
 */
[[nodiscard]] uint16_t mad_requests_next_id(mad_requests *requests);

/**
 * Says whether the network link is up. Without one, every command that is
 * going on ends, the events still to be sent are forgotten, and so are the
 * replies still to be sent.
 *
 * @param requests The requests.
 * @param up Whether it is.
 */
void mad_requests_set_link(mad_requests *requests, bool up);

/**
 * Sends a command to another bridge, in place of any that the same user has
 * sent and that has not ended. Without a link, it fails at once.
 *
 * @param requests The requests.
 * @param now The current time.
 * @param user Which part of the bridge sends it.
 * @param target The other bridge.
 * @param command The command.
 */
void mad_requests_ask(mad_requests *requests, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command);

/**
 * Whether a user's command is still going on.
 *
 * @param requests The requests.
 * @param user Which part of the bridge has sent it.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_requests_is_active(const mad_requests *requests,
                                          mad_command_user user);

/**
 * Finds out whether a user's command has ended since this was last called.
 *
 * @param requests The requests.
 * @param user Which part of the bridge has sent it.
 * @return The command and its reply, or nullptr if it has not.
 */
[[nodiscard]] const mad_command_request *
mad_requests_take_ended(mad_requests *requests, mad_command_user user);

/**
 * Forgets the command that a user has sent.
 *
 * @param requests The requests.
 * @param user Which part of the bridge has sent it.
 */
void mad_requests_cancel(mad_requests *requests, mad_command_user user);

/**
 * Has an interrupt of the bridge's own card sent to the controller of another
 * bridge, in an EVENT message. Interrupts that wait for the same bridge are
 * joined if they are for the same card. If there is no room left, or no link,
 * the interrupt is dropped, as if the message had been lost.
 *
 * @param requests The requests.
 * @param now The current time.
 * @param target The bridge with the controller.
 * @param interrupt The card and what it says.
 */
void mad_requests_notify(mad_requests *requests, mad_instant now,
                         mad_bridge_id target, const mad_card_event *interrupt);

/**
 * Notes that a COMMAND or EVENT request has arrived. If it is a repeated one,
 * the same reply is sent again.
 *
 * @param requests The requests.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param place Where to put the place of its record, to reply with.
 * @return Whether it is new and has to be carried out.
 */
[[nodiscard]] bool mad_requests_take_request(mad_requests *requests,
                                             mad_instant now,
                                             mad_bridge_id source,
                                             const mad_control_header *header,
                                             uint8_t *place);

/**
 * Replies to a request that has been carried out, or has failed.
 *
 * @param requests The requests.
 * @param place The place of the request's record.
 * @param reply What to say.
 */
void mad_requests_reply(mad_requests *requests, uint8_t place,
                        const mad_command_reply *reply);

/**
 * Forgets a request that could not be carried out, as if it had been lost. Its
 * sender then repeats it.
 *
 * @param requests The requests.
 * @param place The place of the request's record.
 */
void mad_requests_forget(mad_requests *requests, uint8_t place);

/**
 * Takes a reply to a COMMAND or EVENT request.
 *
 * @param requests The requests.
 * @param source Who replies.
 * @param header Its control header.
 * @param body What follows the header.
 */
void mad_requests_take_reply(mad_requests *requests, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/**
 * Notices commands and events that have had no reply, and starts the events
 * that waited for an earlier one to end.
 *
 * @param requests The requests.
 * @param now The current time.
 */
void mad_requests_poll(mad_requests *requests, mad_instant now);

/**
 * Finds the next reply, command or event to send, in that order.
 *
 * @param requests The requests.
 * @param own The bridge itself, which they come from.
 * @param now The current time.
 * @param frame Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_requests_send(mad_requests *requests, mad_bridge_id own,
                                     mad_instant now, mad_frame *frame);

/**
 * When the two functions above next have something to do.
 *
 * @param requests The requests.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_requests_next_poll(const mad_requests *requests);

#ifdef __cplusplus
}
#endif
