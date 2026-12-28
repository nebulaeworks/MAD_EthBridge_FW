/**
 * @file
 * What a controller card sees of the system: the Host registers it reads, the
 * commands it sends, and the events it is told of.
 *
 * It only works on its own data. What it needs to know of the bridge is passed
 * in, and what it finds out is returned.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "base/types.h"
#include "card/card.h"
#include "contract/command.h"
#include "contract/host_registers.h"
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

/**
 * What the controller's parts need to know of the bridge, for one call. The
 * pointers are only valid during that call.
 */
typedef struct mad_controller_world {
    /** The shared state, the one in effect and the one that was asked for. */
    const mad_store *store;

    /** The other bridges. */
    const mad_peers *peers;

    /** The settings that are remembered. */
    const mad_remembered_settings *remembered_settings;

    /** What the remembered settings need to look them up. It also has the
     * bridge's ID. */
    mad_remembered_settings_world remembered_settings_world;

    /** How the inputs are doing. */
    const mad_streams *streams;

    /** The bridge's own card, which has the mailbox. */
    mad_card *card;

    /** The requests to other bridges. */
    mad_requests *requests;

    /** What the bridge can do. */
    const mad_bridge_abilities *abilities;

    /** What the Host's VERSION register reads. */
    uint16_t firmware_version;

    /** What the Host's STATUS register reads, see mad_host_status_bit. */
    uint16_t host_status;

    /** The coordinator that the bridge follows, or none. Commands that need a
     * coordinator go there. */
    mad_bridge_id follows;

    /** An interrupt that the bridge's own card has just raised, or nullptr. */
    const mad_card_event *interrupt;

    /** The current time. */
    mad_instant now;
} mad_controller_world;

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
 * How far the bridge has got with a command that it has to carry out itself.
 */
typedef enum mad_own_stage : uint8_t {
    /** There is none. */
    MAD_OWN_NONE,

    /** The bridge has not been told of it yet. */
    MAD_OWN_TO_DO,

    /** The bridge is carrying it out. */
    MAD_OWN_RUNNING,

    /** The bridge has said how it went, and the controller has not taken
     * that yet. */
    MAD_OWN_REPLIED
} mad_own_stage;

/**
 * A command that the bridge has to carry out itself.
 */
typedef struct mad_own_work {
    /** How far it has got. */
    mad_own_stage stage;

    /** How it went, once the stage is MAD_OWN_REPLIED. */
    mad_command_reply reply;
} mad_own_work;

/** Interrupts of other cards that can wait for a bridge's own controller. */
constexpr size_t MAD_INTERRUPTS_MAX = 16;

/**
 * An event, as a controller's registers hold it.
 */
typedef struct mad_event {
    /** What has happened, see mad_event_type. */
    uint16_t type;

    /** The card that it is about, or MAD_HOST_HANDLE. */
    mad_handle card;

    /** The details. */
    uint16_t flags;
} mad_event;

/**
 * What a controller knows about a card that is there.
 */
typedef struct mad_told_card {
    /** The bridge that the card is plugged into. */
    mad_bridge_id bridge;

    /** Its card ID. */
    uint16_t id;

    /** Its handle. */
    mad_handle handle;

    /** Its restart count. */
    uint16_t restarts;

    /** Bit n is set for card fault reason n. */
    uint16_t faults;

    /** Whether the controller knows that it is READY. */
    bool is_added;
} mad_told_card;

/**
 * What a bridge's own controller has been told, and what it still has to be.
 */
typedef struct mad_events {
    /** Whether there was a controller that ran when this was last looked at. */
    bool is_active;

    /** The controller's restart count then. If it changes, everything here
     * starts again from what is there at the time. */
    uint16_t restarts;

    /** Whether there is an event to send. */
    bool has_event;

    /** Whether the card has been asked to take it. */
    bool is_asked;

    /** The event. */
    mad_event event;

    /** Whether the controller knows everything about one state. */
    bool is_settled;

    /** That state. */
    mad_state_version settled;

    /** The sample rate that it knows. */
    uint16_t rate;

    /** The HOST_STATUS that it knows. */
    uint16_t host_status;

    /** How many cards it knows. */
    uint16_t told_count;

    /** Those cards. */
    mad_told_card told[MAD_CARDS_MAX];

    /** How many interrupts wait for it. */
    uint8_t interrupt_count;

    /** Those interrupts, at most one entry for each card. */
    mad_card_event interrupts[MAD_INTERRUPTS_MAX];
} mad_events;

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

    /** If the command is for the bridge itself, how far that has got. */
    mad_own_work own;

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

    /** What it has been told, and what it still has to be. */
    mad_events events;
} mad_controller;

/**
 * Goes on with the mailbox, if the bridge's own card is a controller.
 *
 * @internal
 * It does everything that it can with the card and with other bridges. A
 * command that the bridge has to carry out itself is handed over instead. The
 * bridge does so, tells how it went with mad_controller_take_reply(), now or
 * later, and calls this again, until it returns nullptr.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @return A command that the bridge has to carry out, which stays valid until
 * the next call, or nullptr if there is none.
 */
[[nodiscard]] const mad_command *
mad_controller_poll(mad_controller *controller,
                    const mad_controller_world *world);

/**
 * Tells the controller how the command went that the bridge was to carry out.
 * It is ignored if the controller is not waiting for one, as after a restart.
 *
 * @param controller The controller.
 * @param reply How it went.
 */
void mad_controller_take_reply(mad_controller *controller,
                               const mad_command_reply *reply);

/**
 * When mad_controller_poll() next has something to do, if nothing else
 * happens.
 *
 * @param controller The controller.
 * @return That time, which may be in the past, or MAD_NEVER.
 */
[[nodiscard]] mad_instant
mad_controller_next_poll(const mad_controller *controller);

/**
 * Finds out what the controller has to be told, and tells it one thing at a
 * time through the bridge's own card.
 *
 * @internal
 * It starts again when the controller has restarted. An interrupt in the world
 * waits for the controller, if there is one.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
void mad_controller_poll_events(mad_controller *controller,
                                const mad_controller_world *world);

/**
 * Adds an interrupt to those that wait for the controller. If the card has one
 * already, the flags are added to it.
 *
 * @param controller The controller, which runs.
 * @param interrupt The interrupt.
 * @return Whether there was room. If not, the interrupt is lost.
 */
[[nodiscard]] bool
mad_controller_add_interrupt(mad_controller *controller,
                             const mad_card_event *interrupt);

/**
 * Whether there is a controller that runs.
 *
 * @param controller The controller.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_controller_is_active(const mad_controller *controller);

#ifdef __cplusplus
}
#endif
