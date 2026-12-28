/**
 * @file remembered_settings.h
 * @brief The settings of cards that a bridge remembers, so that they can be
 * given back after a restart.
 */

#pragma once

#include <stdint.h>

#include "base/types.h"
#include "card/card.h"
#include "contract/card_registers.h"
#include "peers/peers.h"
#include "state/state.h"
#include "state/store.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What is remembered about one card.
 */
typedef struct mad_remembered {
    /** The bridge that the card is plugged into. */
    mad_bridge_id bridge;

    /** The card's ID. Settings of another card are not used. */
    uint16_t card_id;

    /** Whether the card's own bridge has been heard since this bridge began to
     * follow its coordinator. Until then, a reply from the coordinator
     * counts. */
    bool reported;

    /** Whether the card has to be given back what is remembered. */
    bool give_back;

    /** Whether all of it has to be given back, because nobody has changed
     * anything on the card since. */
    bool give_all;

    /** The settings. */
    mad_card_settings settings;
} mad_remembered;

/**
 * What is remembered about one entry of the list of peers: whether the peer's
 * settings have been compared, and which bridge and which stay of it that is
 * about.
 */
typedef struct mad_compared {
    /** The bridge that the entry of the list belonged to. */
    mad_bridge_id bridge;

    /** When that bridge was last heard after it had been gone. */
    mad_instant present_since;

    /** Whether this bridge, as coordinator, has worked out which settings to
     * give back to its card, since it came from a state of a lesser kind. What
     * it says after that is not from before. */
    bool is_compared;
} mad_compared;

/**
 * Everything that a bridge remembers, in order of bridge ID.
 */
typedef struct mad_remembered_settings {
    /** How many entries are in use. */
    uint16_t count;

    /** The entries. */
    mad_remembered cards[MAD_CARDS_MAX];

    /** What is remembered about each entry of the list of peers. */
    mad_compared compared[MAD_PEERS_MAX];
} mad_remembered_settings;

/**
 * What the remembered settings have to know about the bridge that they belong
 * to. The bridge puts this together when it asks.
 */
typedef struct mad_remembered_settings_world {
    /** The bridge's own ID. */
    mad_bridge_id own;

    /** Its own card. */
    const mad_card *card;

    /** The state that it holds. */
    const mad_state *held;

    /** What kind of state that is. */
    mad_state_kind kind;

    /** Whether it acts as coordinator. */
    bool is_coordinator;
} mad_remembered_settings_world;

/**
 * Looks up a card's settings: those in use if it is the bridge's own card, or
 * else the last ones that are remembered.
 *
 * @param remembered What is remembered.
 * @param world The bridge that remembers.
 * @param id The card's bridge.
 * @param card_id Its card ID. Settings of a different card do not count.
 * @return The settings, or nullptr if they are not known.
 */
[[nodiscard]] const mad_card_settings *
mad_remembered_settings_find(const mad_remembered_settings *remembered,
                             const mad_remembered_settings_world *world,
                             mad_bridge_id id, uint16_t card_id);

/**
 * Finds the bridge's own card in a state, as it is now.
 *
 * @param world The bridge that remembers. Only its ID and its card count.
 * @param state The state.
 * @return Its entry, or nullptr if the state does not list it, or lists another
 * card in its place.
 */
[[nodiscard]] const mad_state_card *
mad_remembered_settings_own_entry(const mad_remembered_settings_world *world,
                                  const mad_state *state);

/**
 * Looks up settings that the coordinator still has to give back to a card.
 *
 * @param remembered What is remembered.
 * @param id The card's bridge, which may be the coordinator itself.
 * @param card_id Its card ID.
 * @return What is remembered about the card, or nullptr if there is nothing to
 * give back.
 */
[[nodiscard]] const mad_remembered *
mad_remembered_settings_find_gift(const mad_remembered_settings *remembered,
                                  mad_bridge_id id, uint16_t card_id);

/**
 * Notes that a card has all the settings that it was to be given back.
 *
 * @param remembered What is remembered.
 * @param id The card's bridge, which may be the coordinator itself.
 */
void mad_remembered_settings_given(mad_remembered_settings *remembered,
                                   mad_bridge_id id);

/**
 * Notes that the bridge has begun to follow a coordinator, so that what
 * GET_STATE replies say counts until each card's own bridge is heard.
 *
 * @param remembered What is remembered, including which peers have been
 * compared, which are to be compared again.
 */
void mad_remembered_settings_begin_to_follow(
    mad_remembered_settings *remembered);

/**
 * Remembers the settings in a peer's last BRIDGE message, if it follows the
 * same coordinator. If that is this bridge, and the peer has come from a state
 * of a lesser kind, it is to be given back the settings that are remembered
 * instead.
 *
 * @param remembered What is remembered.
 * @param world The bridge that remembers.
 * @param peers The peers.
 * @param peer The peer, which is one of them.
 * @param follows The coordinator that the bridge follows.
 */
void mad_remembered_settings_hear(mad_remembered_settings *remembered,
                                  const mad_remembered_settings_world *world,
                                  const mad_peers *peers, const mad_peer *peer,
                                  mad_bridge_id follows);

/**
 * Remembers the settings in the GET_STATE reply that has just arrived, except
 * for cards whose own bridges have been heard. If a coordinator has taken over
 * a state of a better kind, those cards are to be given back their settings.
 *
 * @param remembered What is remembered.
 * @param world The bridge that remembers, which already holds the state in
 * the reply.
 * @param peers The peers.
 * @param reply The reply, with every part of it.
 * @param is_better Whether the state is of a better kind than the one it
 * replaced.
 */
void mad_remembered_settings_take_reply(
    mad_remembered_settings *remembered,
    const mad_remembered_settings_world *world, const mad_peers *peers,
    const mad_assembly *reply, bool is_better);

/**
 * Lists the settings of every card in the state that the bridge holds.
 *
 * @param remembered What is remembered.
 * @param world The bridge that remembers.
 * @param list Where to put them.
 */
void mad_remembered_settings_collect(const mad_remembered_settings *remembered,
                                     const mad_remembered_settings_world *world,
                                     mad_settings_list *list);

/**
 * Forgets everything, as when the system turns on.
 *
 * @param remembered What is remembered.
 */
void mad_remembered_settings_forget(mad_remembered_settings *remembered);

/**
 * Makes what is remembered about each card follow the defaults of the state,
 * if that uses them.
 *
 * @param remembered What is remembered.
 * @param held The state that the bridge holds.
 */
void mad_remembered_settings_match_defaults(mad_remembered_settings *remembered,
                                            const mad_state *held);

#ifdef __cplusplus
}
#endif
