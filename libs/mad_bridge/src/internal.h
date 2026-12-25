/**
 * @file
 * How the parts of a bridge call each other. Each part has its own file, and
 * only calls those further down this list:
 *
 * - bridge.c takes what happens and hands it to the others.
 * - power.c turns the system on, and starts again when that has happened.
 * - events.c tells controllers what has happened.
 * - controller.c deals with the mailbox of the bridge's own controller.
 * - written.c knows what that controller has written and what has not taken
 *   effect yet.
 * - host.c reads Host registers for controllers.
 * - requests.c carries out commands from controllers.
 * - changes.c makes the changes to the shared state that controllers ask for.
 * - streams.c works out what the bridge's audio has to send and receive.
 * - own_card.c fits the bridge's own card into the system.
 * - follower.c decides which coordinator to follow, and when to take over.
 * - coordinator.c does the coordinator's work: the shared state and its
 *   announcements.
 * - setup.c applies the default setup: routes, and what is written to cards.
 * - rate.c picks the sample rate, and sees a change of rate through.
 * - queue.c keeps the commands to cards that the coordinator has accepted.
 * - exchange.c moves the shared state between bridges.
 * - commands.c exchanges commands with other bridges.
 * - writes.c knows which registers of a card a command may write.
 * - reports.c knows how the inputs of every card are doing.
 * - memory.c remembers the settings of every card.
 * - choice.c decides which state a coordinator takes over from another bridge.
 * - capacity.c decides whether bridges are large enough for the system.
 * - versions.c decides which version runs the system.
 * - peers.c knows which other bridges are there.
 * - self.c says what the bridge itself is and does.
 *
 * What a part further up has to know is returned to bridge.c, which passes
 * it on. defaults.c and routes.c work on a state alone, so any part can use
 * them. audio.c is not part of a bridge, and only shares its types.
 */

#pragma once

#include "mad_bridge/bridge.h"

/**
 * Whether two bridge IDs are the same.
 *
 * @param a The first ID.
 * @param b The second ID.
 * @return Whether they are equal.
 */
static inline bool mad_same_bridge(mad_bridge_id a, mad_bridge_id b) {
    return mad_bridge_id_compare(a, b) == 0;
}

/**
 * Whether two states were made by the same coordinator, without a restart in
 * between.
 *
 * @param a The version of the first state.
 * @param b The version of the second state.
 * @return Whether they were.
 */
static inline bool mad_same_origin(mad_state_version a, mad_state_version b) {
    return mad_same_bridge(a.coordinator, b.coordinator) &&
           a.session == b.session;
}

/** @name power.c
 * @{ */

/**
 * Has the system turned on, if this bridge's own power has just been connected.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_power_poll(mad_bridge *bridge, mad_instant now);

/**
 * When the function above next has something to do, if nothing else happens.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_power_next_poll(const mad_bridge *bridge);

/**
 * Applies the state that waits. If that turns the system on, everything that
 * the bridge remembers about cards is forgotten, and its own starts again.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_power_apply_state(mad_bridge *bridge, mad_instant now);

/** @}
 * @name events.c
 * @{ */

/**
 * Finds out what controllers have to be told, and tells the bridge's own.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_events_poll(mad_bridge *bridge, mad_instant now);

/**
 * Finds the next EVENT message to send.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_events_send(mad_bridge *bridge, mad_instant now,
                                   mad_action *action);

/**
 * When the functions above next have something to do, if nothing else happens.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_events_next_poll(const mad_bridge *bridge);

/**
 * Forgets the messages for other bridges, because the link is down.
 *
 * @param bridge The bridge.
 */
void mad_events_lose_link(mad_bridge *bridge);

/**
 * Takes an EVENT message, or a reply to one.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param body What follows that.
 */
void mad_events_take_message(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/** @}
 * @name controller.c
 * @{ */

/**
 * Goes on with the mailbox, if the bridge's own card is a controller.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_controller_poll(mad_bridge *bridge, mad_instant now);

/**
 * When the function above next has something to do, if nothing else happens.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_controller_next_poll(const mad_bridge *bridge);

/** @}
 * @name written.c
 * @{ */

/**
 * Notes what the bridge's controller has written, if that takes a while to
 * take effect.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param command The command, which has been accepted.
 */
void mad_written_note(mad_bridge *bridge, mad_instant now,
                      const mad_command *command);

/**
 * Forgets the values that have taken effect by now, or that never will.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_written_compare(mad_bridge *bridge, mad_instant now);

/**
 * Whether there is room for everything that a command can write.
 *
 * @param bridge The bridge.
 * @return Whether there is.
 */
[[nodiscard]] bool mad_written_has_room(const mad_bridge *bridge);

/**
 * When the next value is forgotten, whether or not it has taken effect.
 *
 * @param bridge The bridge.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_written_next_end(const mad_bridge *bridge);

/**
 * Reads a Host register for the bridge's controller, with what it has written.
 *
 * @param bridge The bridge.
 * @param address The register.
 * @return Its value.
 */
[[nodiscard]] uint16_t mad_written_read_host(const mad_bridge *bridge,
                                             uint8_t address);

/**
 * Puts what the bridge's controller has written to a card into a reply.
 *
 * @param bridge The bridge.
 * @param command The command, which reads registers of a card.
 * @param reply The reply to change.
 */
void mad_written_show(const mad_bridge *bridge, const mad_command *command,
                      mad_command_reply *reply);

/** @}
 * @name requests.c
 * @{ */

/**
 * How a command went, if that is known already.
 */
typedef struct mad_progress {
    /** Whether it is still being carried out. */
    bool is_pending;

    /** How it went, if not. */
    mad_result result;
} mad_progress;

/**
 * Carries out a command, or begins to. Whoever has sent it is told how it went.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param asker Who that is.
 * @param source The bridge that it comes from, which can be this one.
 * @param command The command.
 */
void mad_requests_carry_out(mad_bridge *bridge, mad_instant now,
                            mad_asker asker, mad_bridge_id source,
                            const mad_command *command);

/**
 * Notices that the card has carried out a command, or can't any more.
 *
 * @param bridge The bridge.
 */
void mad_requests_finish(mad_bridge *bridge);

/**
 * Finds out whether a command from the bridge's own controller has ended since
 * this was last called.
 *
 * @param bridge The bridge.
 * @param reply Where to put how it went.
 * @return Whether one has.
 */
[[nodiscard]] bool mad_requests_take_own_reply(mad_bridge *bridge,
                                               mad_command_reply *reply);

/**
 * Has the card carry out the next command that waits for it. The mailbox gets
 * its turn between this and mad_requests_finish().
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_requests_begin(mad_bridge *bridge, mad_instant now);

/** @}
 * @name changes.c
 * @{ */

/**
 * Whether a bridge can change the shared state now, as its coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it can.
 */
[[nodiscard]] bool mad_changes_are_possible(const mad_bridge *bridge);

/**
 * Carries out a command that writes Host registers, all of it or nothing. The
 * changes go into the draft of the shared state, which is published as soon as
 * no other change is waiting. Registers that only read are passed over.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param command The command.
 * @return How it went. No answer means that this bridge is not the coordinator,
 * or is not ready to be.
 */
[[nodiscard]] mad_result mad_changes_write_host(mad_bridge *bridge,
                                                mad_instant now,
                                                const mad_command *command);

/**
 * Accepts a command that writes CONTROL or INPUT_ENABLE, which is carried out
 * once the shared state allows it.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param entry The card that it is for.
 * @param command The command, which a controller may use.
 * @return Whether it has been accepted. No answer means that this bridge is not
 * the coordinator, that the card is not there, or that there is no room.
 */
[[nodiscard]] mad_result mad_changes_write_card(mad_bridge *bridge,
                                                mad_instant now,
                                                const mad_state_card *entry,
                                                const mad_command *command);

/**
 * Notes that a user has decided on the setup, so that the default one no longer
 * applies.
 *
 * @param state The state to change.
 */
void mad_changes_end_defaults(mad_state *state);

/** @}
 * @name writes.c
 * @{ */

/**
 * What a command writes to a card.
 */
typedef struct mad_write_use {
    /** Whether no controller may write it. */
    bool is_refused;

    /** Whether only the coordinator may have it written. */
    bool needs_coordinator;

    /** Whether the card's setup can't write it all by itself, or not in one
     * transfer. */
    bool needs_transfer;
} mad_write_use;

/**
 * Whether there are registers at the addresses that a command is for.
 *
 * @param command The command.
 * @return Whether there are.
 */
[[nodiscard]] bool mad_write_is_in_range(const mad_command *command);

/**
 * Finds what a command writes to a register.
 *
 * @param command The command, which writes.
 * @param address The register.
 * @param value Where to put it. Left alone if the command does not write it.
 * @return Whether the command writes that register.
 */
bool mad_write_find(const mad_command *command, uint8_t address,
                    uint16_t *value);

/**
 * Finds out what a command writes to a card.
 *
 * @param command The command. One that reads writes nothing, but is refused if
 * there are no such registers.
 * @param caps The CAPS of the card.
 * @return What it writes.
 */
[[nodiscard]] mad_write_use mad_write_examine(const mad_command *command,
                                              uint16_t caps);

/** @}
 * @name self.c
 * @{ */

/**
 * Builds a bridge's BRIDGE message.
 *
 * @param bridge The bridge.
 * @return The message, as things stand.
 */
[[nodiscard]] mad_bridge_message mad_bridge_describe(const mad_bridge *bridge);

/**
 * Finds the bridge's own card in a state, as it is now.
 *
 * @param bridge The bridge.
 * @param state The state.
 * @return Its entry, or nullptr if the state does not list it, or lists another
 * card in its place.
 */
[[nodiscard]] const mad_state_card *mad_own_entry(const mad_bridge *bridge,
                                                  const mad_state *state);

/**
 * Picks a random time for a message that an event has caused.
 *
 * @param bridge The bridge.
 * @param now When the event happened.
 * @return When to send the message.
 */
[[nodiscard]] mad_instant mad_bridge_soon(mad_bridge *bridge, mad_instant now);

/**
 * Picks a REQUEST_ID that has not been used lately.
 *
 * @param bridge The bridge.
 * @return The number, which is never 0. That stands for a message that nobody
 * has asked for.
 */
[[nodiscard]] uint16_t mad_bridge_next_request_id(mad_bridge *bridge);

/** @}
 * @name peers.c
 * @{ */

/**
 * Finds a peer that has been heard before.
 *
 * @param bridge The bridge.
 * @param id The peer's bridge ID.
 * @return The peer, or nullptr.
 */
[[nodiscard]] mad_peer *mad_peers_find(mad_bridge *bridge, mad_bridge_id id);

/**
 * Finds a peer, or makes room for a new one. Once the list is full, it takes
 * the place of one that has gone, or else of one that is less important.
 *
 * @param bridge The bridge.
 * @param sender What the peer says about itself.
 * @param coordinates Whether the peer acts as coordinator.
 * @return The peer, or nullptr if there is no room.
 */
[[nodiscard]] mad_peer *mad_peers_find_or_add(mad_bridge *bridge,
                                              const mad_sender *sender,
                                              bool coordinates);

/**
 * Notes that a peer has just been heard. If it counts, mad_follower_hear()
 * has to be told as well.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param peer The peer.
 */
void mad_peers_hear(mad_bridge *bridge, mad_instant now, mad_peer *peer);

/**
 * Forgets which coordinators the peers follow, because that may change while
 * the link is down.
 *
 * @param bridge The bridge.
 */
void mad_peers_lose_link(mad_bridge *bridge);

/**
 * Notices peers that have not been heard for too long.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_peers_poll(mad_bridge *bridge, mad_instant now);

/**
 * When mad_peers_poll() next has something to do.
 *
 * @param bridge The bridge.
 * @return That time, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_peers_next_poll(const mad_bridge *bridge);

/**
 * Whether a peer is there and speaks this library's version, so that the
 * rules for choosing a coordinator include it.
 *
 * @param peer The peer.
 * @return Whether it counts.
 */
[[nodiscard]] bool mad_peer_counts(const mad_peer *peer);

/**
 * Whether a peer is there, but speaks another version.
 *
 * @param peer The peer.
 * @return Whether that is so.
 */
[[nodiscard]] bool mad_peer_is_foreign(const mad_peer *peer);

/**
 * Whether a peer follows a different coordinator, so that its card is part of
 * another system.
 *
 * @param bridge The coordinator.
 * @param peer The peer.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_peer_is_elsewhere(const mad_bridge *bridge,
                                         const mad_peer *peer);

/** @}
 * @name versions.c
 * @{ */

/**
 * Whether bridges of another version run the system, so that those of this one
 * have to stay out of it.
 *
 * @param bridge The bridge.
 * @return Whether they do.
 */
[[nodiscard]] bool mad_versions_has_to_yield(const mad_bridge *bridge);

/** @}
 * @name capacity.c
 * @{ */

/**
 * Whether a peer is too small for the system that this bridge is part of.
 * mad_bridge_is_too_small() says the same about the bridge itself.
 *
 * @param bridge The bridge.
 * @param peer The peer.
 * @return Whether it is, as far as this bridge can tell.
 */
[[nodiscard]] bool mad_peer_is_too_small(const mad_bridge *bridge,
                                         const mad_peer *peer);

/**
 * Whether enough is known about a card to list it: what it is, or that it
 * has a fault.
 *
 * @param message What its bridge says.
 * @return Whether there is.
 */
[[nodiscard]] bool mad_card_is_known(const mad_bridge_message *message);

/**
 * Decides which bridges and cards are part of the system, so that it never
 * outgrows the smallest CAPACITY in it.
 *
 * @param bridge The coordinator, whose peers and own card are given places.
 * @param state The state that is about to be changed.
 */
void mad_capacity_assign_places(mad_bridge *bridge, const mad_state *state);

/** @}
 * @name choice.c
 * @{ */

/**
 * How much a state is worth keeping, the least first.
 */
typedef enum mad_state_kind : uint8_t {
    /** It is new, or there is none. */
    MAD_KIND_NEW,

    /** It is established, but nobody has decided on it. */
    MAD_KIND_UNTOUCHED,

    /** It is chosen. */
    MAD_KIND_CHOSEN
} mad_state_kind;

/**
 * What kind of state a bridge holds itself.
 *
 * @param bridge The bridge.
 * @return The kind.
 */
[[nodiscard]] mad_state_kind mad_choice_own_kind(const mad_bridge *bridge);

/**
 * Whether a bridge first has to tell its new coordinator what it holds, before
 * it takes that one's state, because that is of a better kind. The coordinator
 * may have to give back settings to its card.
 *
 * @param bridge The bridge.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_choice_introduces_itself(const mad_bridge *bridge);

/**
 * Whether a peer that follows this coordinator still holds a state of a lesser
 * kind, from before it did.
 *
 * @param bridge The coordinator.
 * @param peer The peer.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_choice_is_behind(const mad_bridge *bridge,
                                        const mad_peer *peer);

/**
 * Finds a peer whose state the coordinator has to fetch, because it may have
 * to replace its own.
 *
 * @param bridge The coordinator.
 * @return The peer, or nullptr if there is none.
 */
[[nodiscard]] const mad_peer *mad_choice_find_state(const mad_bridge *bridge);

/**
 * Whether the state that has just arrived is to replace the coordinator's
 * own. A chosen state wins over one that is not, but only if it lists every
 * card that is there.
 *
 * @param bridge The coordinator, which has every part of the state.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_choice_takes_over(const mad_bridge *bridge);

/** @}
 * @name commands.c
 * @{ */

/**
 * Sends a command to another bridge, in place of any that the same user has
 * sent and that has not ended. Without a link, it fails at once.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param user Which part of the bridge sends it.
 * @param target The other bridge.
 * @param command The command.
 */
void mad_commands_ask(mad_bridge *bridge, mad_instant now,
                      mad_command_user user, mad_bridge_id target,
                      const mad_command *command);

/**
 * Finds out whether a user's command has ended since this was last called.
 *
 * @param bridge The bridge.
 * @param user Which part of the bridge has sent it.
 * @return The command and its reply, or nullptr if it has not.
 */
[[nodiscard]] const mad_command_request *
mad_commands_take_ended(mad_bridge *bridge, mad_command_user user);

/**
 * Forgets the command that a user has sent.
 *
 * @param bridge The bridge.
 * @param user Which part of the bridge has sent it.
 */
void mad_commands_cancel(mad_bridge *bridge, mad_command_user user);

/**
 * Ends every command, and forgets any replies still to be sent, because the
 * link is down.
 *
 * @param bridge The bridge.
 */
void mad_commands_lose_link(mad_bridge *bridge);

/**
 * Notes that a COMMAND or EVENT request has arrived. If it is a repeated one,
 * the same reply is sent again.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @return Its record if it is new and has to be carried out, or nullptr.
 */
[[nodiscard]] mad_request_record *
mad_commands_take_request(mad_bridge *bridge, mad_instant now,
                          mad_bridge_id source,
                          const mad_control_header *header);

/**
 * Replies to a request that has been carried out, or has failed.
 *
 * @param bridge The bridge.
 * @param record The request's record.
 * @param reply What to say.
 */
void mad_commands_reply(const mad_bridge *bridge, mad_request_record *record,
                        const mad_command_reply *reply);

/**
 * Takes a reply to a COMMAND request.
 *
 * @param bridge The bridge.
 * @param source Who replies.
 * @param header Its control header.
 * @param body What follows the header.
 */
void mad_commands_take_reply(mad_bridge *bridge, mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/**
 * Notices commands that have had no reply.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_commands_poll(mad_bridge *bridge, mad_instant now);

/**
 * Finds the next command or reply to send.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_commands_send(mad_bridge *bridge, mad_instant now,
                                     mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_commands_next_poll(const mad_bridge *bridge);

/** @}
 * @name memory.c
 * @{ */

/**
 * Looks up a card's settings: those in use if it is the bridge's own card, or
 * else the last ones that are remembered.
 *
 * @param bridge The bridge.
 * @param id The card's bridge.
 * @param card_id Its card ID. Settings of a different card do not count.
 * @return The settings, or nullptr if they are not known.
 */
[[nodiscard]] const mad_card_settings *
mad_memory_find(const mad_bridge *bridge, mad_bridge_id id, uint16_t card_id);

/**
 * Looks up settings that the coordinator still has to give back to a card.
 *
 * @param bridge The coordinator.
 * @param id The card's bridge, which may be the coordinator itself.
 * @param card_id Its card ID.
 * @return What is remembered about the card, or nullptr if there is nothing to
 * give back.
 */
[[nodiscard]] const mad_remembered *
mad_memory_find_gift(const mad_bridge *bridge, mad_bridge_id id,
                     uint16_t card_id);

/**
 * Notes that a card has all the settings that it was to be given back.
 *
 * @param bridge The coordinator.
 * @param id The card's bridge, which may be the coordinator itself.
 */
void mad_memory_given(mad_bridge *bridge, mad_bridge_id id);

/**
 * Notes that the bridge has begun to follow a coordinator, so that what
 * GET_STATE replies say counts until each card's own bridge is heard.
 *
 * @param bridge The bridge.
 */
void mad_memory_begin_to_follow(mad_bridge *bridge);

/**
 * Remembers the settings in a peer's last BRIDGE message, if it follows the
 * same coordinator. If that is this bridge, and the peer has come from a state
 * of a lesser kind, it is to be given back the settings that are remembered
 * instead.
 *
 * @param bridge The bridge.
 * @param peer The peer.
 */
void mad_memory_hear(mad_bridge *bridge, mad_peer *peer);

/**
 * Remembers the settings in the GET_STATE reply that has just arrived, except
 * for cards whose own bridges have been heard. If a coordinator has taken over
 * a state of a better kind, those cards are to be given back their settings.
 *
 * @param bridge The bridge, which has every part of the reply, and holds its
 * state.
 * @param is_better Whether that is of a better kind than the one it replaced.
 */
void mad_memory_take_reply(mad_bridge *bridge, bool is_better);

/**
 * Lists the settings of every card in the state that the bridge holds.
 *
 * @param bridge The bridge.
 * @param list Where to put them.
 */
void mad_memory_list(const mad_bridge *bridge, mad_settings_list *list);

/** @}
 * @name follower.c
 * @{ */

/**
 * Starts listening for a coordinator.
 *
 * @param bridge The bridge, which has just started.
 * @param now The current time.
 */
void mad_follower_start(mad_bridge *bridge, mad_instant now);

/**
 * Notes that a peer that counts has been heard, which may mean that the
 * bridge is no longer cut off.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_follower_hear(mad_bridge *bridge, mad_instant now);

/**
 * Takes a peer's announcement that it is coordinator, once it has been
 * stored in the peer.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param peer The peer.
 */
void mad_follower_take_announcement(mad_bridge *bridge, mad_instant now,
                                    const mad_peer *peer);

/**
 * Follows, leaves or replaces a coordinator if it is time to.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_follower_poll(mad_bridge *bridge, mad_instant now);

/**
 * When mad_follower_poll() next has something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_follower_next_poll(const mad_bridge *bridge);

/** @}
 * @name coordinator.c
 * @{ */

/**
 * Makes a bridge the coordinator.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_begin(mad_bridge *bridge, mad_instant now);

/**
 * Stops being the coordinator.
 *
 * @param bridge The bridge.
 */
void mad_coordinator_stop(mad_bridge *bridge);

/**
 * Starts or stops a coordinator's messages as its link comes and goes.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_change_link(mad_bridge *bridge, mad_instant now);

/**
 * Builds a coordinator's announcement.
 *
 * @param bridge The bridge.
 * @return The announcement, as things stand.
 */
[[nodiscard]] mad_coordinator_message
mad_coordinator_describe(const mad_bridge *bridge);

/**
 * Takes the outcome of asking a peer for its state.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param target The peer that was asked.
 * @param received Whether its state is now held.
 */
void mad_coordinator_adopted(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id target, bool received);

/**
 * Publishes a new shared state if anything in it has to change.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_coordinator_poll(mad_bridge *bridge, mad_instant now);

/**
 * Finds the next message that only the coordinator sends.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_coordinator_send(mad_bridge *bridge, mad_instant now,
                                        mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_coordinator_next_poll(const mad_bridge *bridge);

/** @}
 * @name exchange.c
 * @{ */

/**
 * How asking a peer for its shared state went. If this bridge is the
 * coordinator, mad_coordinator_adopted() has to be told once it has ended.
 */
typedef enum mad_exchange_outcome {
    /** It has not ended just now, or nothing had been asked for. */
    MAD_EXCHANGE_NOT_ENDED,

    /** The state is now held. */
    MAD_EXCHANGE_RECEIVED,

    /** The state did not arrive, or was of no use. */
    MAD_EXCHANGE_FAILED,

    /** The state is too large for this bridge, which must not coordinate the
     * system that it belongs to. */
    MAD_EXCHANGE_TOO_LARGE,
} mad_exchange_outcome;

/**
 * Asks a peer for its shared state.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param target The peer.
 */
void mad_exchange_ask(mad_bridge *bridge, mad_instant now,
                      mad_bridge_id target);

/**
 * Forgets the state that has been asked for, but not what other bridges
 * have asked for.
 *
 * @param bridge The bridge.
 */
void mad_exchange_cancel(mad_bridge *bridge);

/**
 * Forgets every request, in both directions, because the link is down.
 *
 * @param bridge The bridge.
 */
void mad_exchange_lose_link(mad_bridge *bridge);

/**
 * Takes a GET_STATE request.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who asks.
 * @param request_id Their REQUEST_ID.
 */
void mad_exchange_take_request(mad_bridge *bridge, mad_instant now,
                               mad_bridge_id source, uint16_t request_id);

/**
 * Takes a GET_STATE reply.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who replies.
 * @param header Its control header.
 * @param body What follows the header.
 * @return Whether that ended this bridge's own request, and how.
 */
[[nodiscard]] mad_exchange_outcome
mad_exchange_take_reply(mad_bridge *bridge, mad_instant now,
                        mad_bridge_id source, const mad_control_header *header,
                        const uint8_t *body);

/**
 * Takes a STATE message.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param body What follows the header.
 */
void mad_exchange_take_state(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body);

/**
 * Whether a bridge keeps its own state for now, rather than its coordinator's.
 * It then keeps the settings that it remembers as well, whatever other bridges
 * report.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_exchange_keeps_state(const mad_bridge *bridge,
                                            mad_instant now);

/**
 * Notices missed states and requests that have had no reply.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether that ended this bridge's own request, and how.
 */
[[nodiscard]] mad_exchange_outcome mad_exchange_poll(mad_bridge *bridge,
                                                     mad_instant now);

/**
 * Finds the next request or reply to send.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_exchange_send(mad_bridge *bridge, mad_instant now,
                                     mad_action *action);

/**
 * When the two functions above next have something to do.
 *
 * @param bridge The bridge.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant mad_exchange_next_poll(const mad_bridge *bridge);

/** @}
 * @name setup.c
 * @{ */

/**
 * Adds the routes that the default setup is missing, if it is in charge.
 *
 * @param bridge The coordinator.
 * @param state The state to change, whose card list is up to date.
 */
void mad_setup_add_routes(mad_bridge *bridge, mad_state *state);

/**
 * Writes ENABLE and INPUT_ENABLE to the next card that differs from what the
 * setup wants, once the state in effect is up to date.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 */
void mad_setup_write_cards(mad_bridge *bridge, mad_instant now);

/**
 * Notices that a command from mad_setup_write_cards() has ended.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
void mad_setup_poll(mad_bridge *bridge, mad_instant now);

/**
 * Gives every remembered card the ENABLE and INPUT_ENABLE that the default
 * setup calls for, if it is in charge. They may have changed while the card was
 * away.
 *
 * @param bridge The bridge.
 */
void mad_setup_match_memory(mad_bridge *bridge);

/** @}
 * @name rate.c
 * @{ */

/**
 * Picks a new sample rate if there is a reason to, and ends a rate change once
 * the cards are ready for that.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state to change, whose cards and routes are up to date.
 * @param is_startup Whether startup has just been completed.
 * @return Whether anything changed.
 */
[[nodiscard]] bool mad_rate_review(mad_bridge *bridge, mad_instant now,
                                   mad_state *state, bool is_startup);

/** @}
 * @name queue.c
 * @{ */

/**
 * Adds a command to those that the coordinator has accepted.
 *
 * @param bridge The coordinator.
 * @param command The command.
 * @return Whether there was room for it.
 */
[[nodiscard]] bool mad_queue_add(mad_bridge *bridge,
                                 const mad_command *command);

/**
 * Removes one of them.
 *
 * @param bridge The coordinator.
 * @param at Its place, from 0.
 */
void mad_queue_remove(mad_bridge *bridge, uint8_t at);

/**
 * Finds what they write to a register in the end.
 *
 * @param bridge The coordinator.
 * @param handle The card.
 * @param address The register.
 * @param value Where to put it. Left alone if none of them writes it.
 * @return Whether any of them does.
 */
bool mad_queue_find(const mad_bridge *bridge, mad_handle handle,
                    uint8_t address, uint16_t *value);

/** @}
 * @name streams.c
 * @{ */

/**
 * Tells the bridge's audio what to do, if that has changed.
 *
 * @param bridge The bridge.
 * @param action Where to put that.
 * @return Whether it has.
 */
[[nodiscard]] bool mad_streams_poll(mad_bridge *bridge, mad_action *action);

/** @}
 * @name reports.c
 * @{ */

/**
 * Picks the time of the first report.
 *
 * @param bridge The bridge, which has just started.
 * @param now The current time.
 */
void mad_reports_start(mad_bridge *bridge, mad_instant now);

/**
 * Forgets every report, because the whole system starts again.
 *
 * @param bridge The bridge.
 */
void mad_reports_forget(mad_bridge *bridge);

/**
 * Asks the bridge's audio for a report if it is time for that.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put the question.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_reports_poll(mad_bridge *bridge, mad_instant now,
                                    mad_action *action);

/**
 * Takes the answer, which is then sent to the other bridges.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param report How the inputs of its card have been doing.
 */
void mad_reports_take_own(mad_bridge *bridge, mad_instant now,
                          const mad_audio_report *report);

/**
 * Sends that to the other bridges, if it has not been.
 *
 * @param bridge The bridge.
 * @param action Where to put the message.
 * @return Whether there was anything to send.
 */
[[nodiscard]] bool mad_reports_send(mad_bridge *bridge, mad_action *action);

/**
 * Takes a REPORT message.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param header Its control header.
 * @param body What follows that.
 */
void mad_reports_take_message(mad_bridge *bridge, mad_instant now,
                              mad_bridge_id source,
                              const mad_control_header *header,
                              const uint8_t *body);

/**
 * Finds the last report about a route.
 *
 * @param bridge The bridge.
 * @param route The route.
 * @return The report, or nullptr if there has been none since the input was
 * given this source.
 */
[[nodiscard]] const mad_input_report *
mad_reports_find(const mad_bridge *bridge, const mad_state_route *route);

/**
 * Whether the source of a route should be sending its stream.
 *
 * @param bridge The bridge.
 * @param state The state that the route is in.
 * @param route The route.
 * @return Whether it is there and enabled, as far as this bridge knows.
 */
[[nodiscard]] bool mad_reports_is_expected(const mad_bridge *bridge,
                                           const mad_state *state,
                                           const mad_state_route *route);

/**
 * Whether a card has an input that has not received its stream for so long that
 * this is a fault.
 *
 * @param bridge The coordinator.
 * @param state The state that lists the card.
 * @param card The card.
 * @return Whether it has.
 */
[[nodiscard]] bool mad_reports_has_fault(mad_bridge *bridge,
                                         const mad_state *state,
                                         const mad_state_card *card);

/** @}
 * @name own_card.c
 * @{ */

/**
 * Gives the bridge's own card its settings back once they have been looked up.
 *
 * @param bridge The bridge.
 */
void mad_own_card_poll(mad_bridge *bridge);

/**
 * Tells the bridge's own card what the state in effect asks of it.
 *
 * @param bridge The bridge.
 */
void mad_own_card_give_orders(mad_bridge *bridge);

/** @} */
