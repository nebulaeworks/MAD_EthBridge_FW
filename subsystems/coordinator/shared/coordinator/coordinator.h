/**
 * @file coordinator.h
 * @brief A bridge's work as coordinator: the shared state and the cards in it,
 * the rate, the settings of the cards, the commands from controllers, and what
 * it sends to the other bridges. Section 7 of the transport specification has
 * the rules.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "card/card.h"
#include "clock/clock.h"
#include "contract/command.h"
#include "peers/peers.h"
#include "remembered_settings/remembered_settings.h"
#include "requests/requests.h"
#include "state/state.h"
#include "state/store.h"
#include "streams/streams.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Commands to cards that a coordinator can have accepted and not sent yet. */
constexpr size_t MAD_QUEUE_MAX = 16;

/**
 * Commands in the order in which they were accepted. Only the coordinator
 * changes it.
 */
typedef struct mad_command_queue {
    /** The commands. */
    mad_command commands[MAD_QUEUE_MAX];

    /** How many there are. */
    uint8_t count;
} mad_command_queue;

/**
 * What the coordinator has decided about a bridge and its card.
 */
typedef enum mad_place : uint8_t {
    /** Nothing yet, because too little is known about it. */
    MAD_PLACE_UNDECIDED,

    /** It is part of the system. */
    MAD_PLACE_IN,

    /** The system is too large for it, or it speaks another version. Its card
     * is listed with a fault. */
    MAD_PLACE_TOO_SMALL,

    /** There is no room for it. Its card is not listed. */
    MAD_PLACE_LEFT_OUT
} mad_place;

/**
 * What the coordinator keeps about one entry of the list of peers.
 */
typedef struct mad_note {
    /** The bridge that the entry of the list belonged to. */
    mad_bridge_id bridge;

    /** What the coordinator has decided about it. */
    mad_place place;

    /** Whether the coordinator has added its card to the state and has not
     * looked at it since. */
    bool is_newcomer;

    /** When the coordinator may next write to its card. */
    mad_instant write_from;
} mad_note;

/**
 * What the coordinator has decided about its own card, and about the size of
 * the system.
 */
typedef struct mad_places {
    /** Whether there is room for its own card. */
    mad_place own;

    /** The smallest CAPACITY in the system. */
    uint8_t capacity;
} mad_places;

/**
 * What the coordinator remembers about the sample rate.
 */
typedef struct mad_rate {
    /** Whether a user has asked for a rate, so that it is picked again. */
    bool requested;

    /** Whether the current rate has been applied by every bridge yet. */
    bool applies;

    /** When the current rate began to apply. */
    mad_instant since;
} mad_rate;

/**
 * What the coordinator remembers about writing to cards.
 */
typedef struct mad_setup {
    /** Whether a command from the queue is on its way, as the request of
     * MAD_USER_SETUP. */
    bool sends_queued;

    /** The place of that command in the queue. */
    uint8_t sent_at;

    /** Whether its own card has been added to the state, and has not been
     * looked at since. */
    bool own_is_newcomer;
} mad_setup;

/**
 * What the coordinator remembers about what it has sent, and what it still
 * has to send.
 */
typedef struct mad_broadcast {
    /** When its next announcement is due. */
    mad_instant announce_due;

    /** Whether it has announced itself yet. */
    bool has_announced;

    /** Its last announcement. */
    mad_coordinator_message announced;

    /** How many more times to send the newest state to all bridges. */
    uint8_t rounds;

    /** The next part to send. */
    uint8_t part;

    /** When to send it. */
    mad_instant part_due;

    /** When this round of sending it began. */
    mad_instant round_began;
} mad_broadcast;

/**
 * A bridge's work as coordinator. It only matters while the bridge follows
 * itself.
 */
typedef struct mad_coordinator {
    /** The commands from controllers that write CONTROL or INPUT_ENABLE, in
     * the order in which it accepted them. */
    mad_command_queue queue;

    /** How it gives the cards the settings that they should have. */
    mad_setup setup;

    /** Which bridges and cards have room, and how large the system may
     * become. */
    mad_places places;

    /** Whether it has been asked to turn the system on. That waits until every
     * bridge has turned its card off. */
    bool power_on_due;

    /** What it remembers about the sample rate. */
    mad_rate rate;

    /** When it became coordinator, or last took over a state. */
    mad_instant since;

    /** Whether its next change has to start a new generation. */
    bool new_generation;

    /** When to look again at whether the shared state needs to change. */
    mad_instant review_due;

    /** What it announces and sends to the other bridges. */
    mad_broadcast broadcast;

    /** What it keeps about each entry of the list of peers. */
    mad_note notes[MAD_PEERS_MAX];

    /** The generation number of the last state that it began, which it keeps
     * when it stops and begins again. */
    uint32_t last_generation;

    /** When it last turned the system on, which it keeps when it stops and
     * begins again. */
    mad_instant turned_on;

    /** The number that it chose when the bridge started, for the versions of
     * the states that it makes. */
    uint16_t session;
} mad_coordinator;

/**
 * What the coordinator depends on in the bridge, which the bridge puts
 * together when it asks.
 */
typedef struct mad_coordinator_world {
    /** The state in effect, the draft, and the one that waits. */
    mad_store *store;

    /** The peers, which it only changes through
     * mad_peers_take_settings(). */
    mad_peers *peers;

    /** The commands that wait for an answer. */
    mad_requests *requests;

    /** What is remembered about cards. */
    mad_remembered_settings *remembered_settings;

    /** What the remembered settings have to know about the bridge, which
     * includes the bridge's own ID. */
    mad_remembered_settings_world remembered_settings_world;

    /** The bridge's own card, which is written to. */
    mad_card *card;

    /** The clock, for the time that a change applies. */
    const mad_clock *clock;

    /** What the bridge says about its own card, or nullptr if the call does
     * not need to look at it. */
    const mad_bridge_message *own;

    /** The bridge that it follows, or itself. */
    mad_bridge_id follows;

    /** What is known about the streams, to tell whether a card's input has
     * none. */
    mad_streams *streams;

    /** Whether the link is up. */
    bool link_up;

    /** The current time. */
    mad_instant now;
} mad_coordinator_world;

/**
 * Prepares the coordinator when the bridge starts.
 *
 * @param coordinator The coordinator's work.
 * @param session A number that the bridge has chosen, which tells the states
 * that it makes from those of an earlier start.
 */
void mad_coordinator_start(mad_coordinator *coordinator, uint16_t session);

/**
 * Starts the work as coordinator, with nothing left of any before, except what
 * it has to keep to number its states.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param first When to make the first announcement, if the link is up.
 */
void mad_coordinator_begin(mad_coordinator *coordinator,
                           const mad_coordinator_world *world,
                           mad_instant first);

/**
 * Stops the work as coordinator.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 */
void mad_coordinator_stop(mad_coordinator *coordinator,
                          const mad_coordinator_world *world);

/**
 * Notes that the link has changed. What was announced before says nothing
 * about who follows the coordinator now.
 *
 * @param coordinator The coordinator's work.
 * @param link_up Whether the link is up.
 * @param first When to make the first announcement, if the link is up.
 */
void mad_coordinator_change_link(mad_coordinator *coordinator, bool link_up,
                                 mad_instant first);

/**
 * Notes that the coordinator has adopted a state, or has failed to get one
 * from a peer.
 *
 * @internal
 * A peer that does not send its state is passed over until its next BRIDGE
 * message, by forgetting what it holds.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param received Whether the state was received.
 * @return Whether the peer that was asked is to be passed over.
 */
[[nodiscard]] bool mad_coordinator_adopted(mad_coordinator *coordinator,
                                           const mad_coordinator_world *world,
                                           bool received);

/**
 * Notes that it is time to look at whether the shared state has to change,
 * and when to look again.
 *
 * @param coordinator The coordinator's work.
 * @param now The current time.
 * @return Whether it is time.
 */
[[nodiscard]] bool mad_coordinator_begin_review(mad_coordinator *coordinator,
                                                mad_instant now);

/**
 * Brings the shared state up to date with what the bridges say and what the
 * controllers have asked for, and publishes it if it has changed. Then writes
 * to the cards whatever they still need.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 */
void mad_coordinator_review(mad_coordinator *coordinator,
                            const mad_coordinator_world *world);

/**
 * Makes the next frame that the coordinator has to send, if there is one.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @param frame Where to put what to send.
 * @return Whether there is anything to send.
 */
[[nodiscard]] bool mad_coordinator_send(mad_coordinator *coordinator,
                                        const mad_coordinator_world *world,
                                        mad_frame *frame);

/**
 * What the coordinator announces, or would announce now.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @return The announcement.
 */
[[nodiscard]] mad_coordinator_message
mad_coordinator_announcement(const mad_coordinator *coordinator,
                             const mad_coordinator_world *world);

/**
 * When the coordinator next has something to do.
 *
 * @param coordinator The coordinator's work.
 * @param reviews Whether it looks at the shared state, which it does not while
 * it waits for one.
 * @return The time, or never.
 */
[[nodiscard]] mad_instant
mad_coordinator_next_poll(const mad_coordinator *coordinator, bool reviews);

/**
 * Notices that a command to a card has ended.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 */
void mad_coordinator_poll_setup(mad_coordinator *coordinator,
                                const mad_coordinator_world *world);

/**
 * Accepts a command that writes CONTROL or INPUT_ENABLE, which is carried out
 * once the shared state allows it.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param entry The card that it is for.
 * @param command The command, which a controller may use.
 * @return Whether it has been accepted. No answer means that the card is not
 * there, or that there is no room.
 */
[[nodiscard]] mad_result mad_coordinator_write_card(
    mad_coordinator *coordinator, const mad_coordinator_world *world,
    const mad_state_card *entry, const mad_command *command);

/**
 * Carries out a command that writes Host registers, all of it or nothing. The
 * changes go into the draft of the shared state, which is published as soon as
 * no other change is waiting. Registers that only read are passed over.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param command The command.
 * @return How it went.
 */
[[nodiscard]] mad_result
mad_coordinator_write_host(mad_coordinator *coordinator,
                           const mad_coordinator_world *world,
                           const mad_command *command);

/**
 * Notes that a controller has asked for the system to be turned on.
 *
 * @param coordinator The coordinator's work.
 */
void mad_coordinator_ask_power_on(mad_coordinator *coordinator);

/**
 * Notes that its next change has to start a new generation.
 *
 * @param coordinator The coordinator's work.
 */
void mad_coordinator_ask_new_generation(mad_coordinator *coordinator);

#ifdef __cplusplus
}
#endif
