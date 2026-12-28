/**
 * @file setup.h
 * @brief How the coordinator gives the cards the settings that they should
 * have: the default routes, and the writes to each card.
 */

#pragma once

#include <stdint.h>

#include "coordinator/coordinator.h"

#include "notes.h"

#include "base/types.h"
#include "card/card.h"
#include "peers/peers.h"
#include "queue.h"
#include "remembered_settings/remembered_settings.h"
#include "requests/requests.h"
#include "state/state.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What the setup depends on in the bridge, which it puts together when it
 * asks.
 */
typedef struct mad_setup_world {
    /** The state in effect. */
    const mad_state *current;

    /** The peers, which it only changes through
     * mad_peers_take_settings(). */
    mad_peers *peers;

    /** What the coordinator keeps about each of them. */
    mad_note *notes;

    /** The commands that wait for an answer. */
    mad_requests *requests;

    /** What is remembered about cards. */
    mad_remembered_settings *remembered_settings;

    /** What the remembered settings have to know about the bridge. */
    mad_remembered_settings_world remembered_settings_world;

    /** The commands from controllers that wait to be written to cards. */
    mad_command_queue *queue;

    /** The bridge's own card, which is written to. */
    mad_card *card;

    /** What the bridge says about its own card, or nullptr if the setup does
     * not need to look at it. */
    const mad_bridge_message *own;

    /** The bridge that the card follows, or the bridge itself. */
    mad_bridge_id follows;

    /** The smallest CAPACITY in the system. */
    uint8_t capacity;

    /** Whether the link is up. */
    bool link_up;

    /** Whether a new state is waiting to be applied. */
    bool next_waiting;

    /** The current time. */
    mad_instant now;
} mad_setup_world;

/**
 * Adds the routes that the default setup is missing, if it is in charge.
 *
 * @param setup What the coordinator remembers about writing to cards.
 * @param world What the setup depends on.
 * @param state The state to change, whose card list is up to date.
 */
void mad_setup_add_routes(mad_setup *setup, const mad_setup_world *world,
                          mad_state *state);

/**
 * Writes ENABLE and INPUT_ENABLE to the next card that differs from what the
 * setup wants, once the state in effect is up to date. The world has to say
 * what the bridge says about its own card.
 *
 * @param setup What the coordinator remembers about writing to cards.
 * @param world What the setup depends on.
 */
void mad_setup_write_cards(mad_setup *setup, const mad_setup_world *world);

/**
 * Notices that a command from mad_setup_write_cards() has ended.
 *
 * @param setup What the coordinator remembers about writing to cards.
 * @param world What the setup depends on.
 * @return Whether the coordinator should look at the state again.
 */
[[nodiscard]] bool mad_setup_poll(mad_setup *setup,
                                  const mad_setup_world *world);

/**
 * Whether the coordinator's own card has only just been added.
 *
 * @param setup What the coordinator remembers about writing to cards.
 * @return Whether it has.
 */
[[nodiscard]] bool mad_setup_own_is_newcomer(const mad_setup *setup);

/**
 * Notes that the coordinator's own card has just been added, if it has.
 *
 * @param setup What the coordinator remembers about writing to cards.
 * @param is_newcomer Whether it has.
 */
void mad_setup_add_newcomer(mad_setup *setup, bool is_newcomer);

/**
 * Forgets that the coordinator's own card is new, because that was about
 * another state.
 *
 * @param setup What the coordinator remembers about writing to cards.
 */
void mad_setup_forget_newcomer(mad_setup *setup);

/**
 * Forgets the command from the queue that was on its way, so that it is not
 * taken for one that is still to be answered.
 *
 * @param setup What the coordinator remembers about writing to cards.
 */
void mad_setup_forget_queued(mad_setup *setup);

#ifdef __cplusplus
}
#endif
