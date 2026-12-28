#include "remembered_settings/remembered_settings.h"

#include <string.h>

#include "rules/defaults.h"

/**
 * Finds where a bridge's card is remembered, or would have to be.
 *
 * @param remembered What is remembered.
 * @param bridge The bridge.
 * @return The place of the first entry whose bridge ID is not lower.
 */
static size_t place_of(const mad_remembered_settings *remembered,
                       mad_bridge_id bridge) {
    size_t low = 0;
    size_t high = remembered->count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (mad_bridge_id_compare(remembered->cards[middle].bridge, bridge) <
            0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

/**
 * Makes room by forgetting a card that the shared state does not list.
 *
 * @param remembered What is remembered.
 * @param held The state that the bridge holds.
 * @return Whether there is room now. There is, unless every card that is
 * remembered is listed.
 */
static bool make_room(mad_remembered_settings *remembered,
                      const mad_state *held) {
    if (remembered->count < MAD_CARDS_MAX) {
        return true;
    }
    size_t at = 0;
    while (at < remembered->count &&
           mad_state_find_card(held, remembered->cards[at].bridge) != nullptr) {
        ++at;
    }
    if (at == remembered->count) {
        return false;
    }
    --remembered->count;
    for (; at < remembered->count; ++at) {
        remembered->cards[at] = remembered->cards[at + 1];
    }
    return true;
}

/**
 * Finds the entry for a bridge's card, or adds one.
 *
 * @param remembered What is remembered.
 * @param held The state that the bridge holds.
 * @param id The card's bridge.
 * @return The entry, or nullptr if there is no room.
 */
static mad_remembered *find_or_add(mad_remembered_settings *remembered,
                                   const mad_state *held, mad_bridge_id id) {
    size_t at = place_of(remembered, id);
    if (at < remembered->count &&
        mad_same_bridge(remembered->cards[at].bridge, id)) {
        return &remembered->cards[at];
    }
    if (!make_room(remembered, held)) {
        return nullptr;
    }
    at = place_of(remembered, id);
    for (size_t i = remembered->count; i > at; --i) {
        remembered->cards[i] = remembered->cards[i - 1];
    }
    ++remembered->count;
    memset(&remembered->cards[at], 0, sizeof remembered->cards[at]);
    remembered->cards[at].bridge = id;
    return &remembered->cards[at];
}

/**
 *
 */
const mad_card_settings *
mad_remembered_settings_find(const mad_remembered_settings *remembered,
                             const mad_remembered_settings_world *world,
                             mad_bridge_id id, uint16_t card_id) {
    const mad_card *own = world->card;
    if (mad_same_bridge(id, world->own) && mad_card_knows_settings(own) &&
        own->own.card_id == card_id) {
        return &own->own.values;
    }
    const size_t at = place_of(remembered, id);
    const bool is_known = at < remembered->count &&
                          mad_same_bridge(remembered->cards[at].bridge, id) &&
                          remembered->cards[at].card_id == card_id;
    return is_known ? &remembered->cards[at].settings : nullptr;
}

/**
 *
 */
const mad_state_card *
mad_remembered_settings_own_entry(const mad_remembered_settings_world *world,
                                  const mad_state *state) {
    const mad_state_card *entry = mad_state_find_card(state, world->own);
    const mad_card_identity *own = &world->card->identity;
    return own->contract != 0 && entry != nullptr && entry->card.id == own->id
               ? entry
               : nullptr;
}

/**
 *
 */
const mad_remembered *
mad_remembered_settings_find_gift(const mad_remembered_settings *remembered,
                                  mad_bridge_id id, uint16_t card_id) {
    const size_t at = place_of(remembered, id);
    const bool is_due = at < remembered->count &&
                        mad_same_bridge(remembered->cards[at].bridge, id) &&
                        remembered->cards[at].card_id == card_id &&
                        remembered->cards[at].give_back;
    return is_due ? &remembered->cards[at] : nullptr;
}

/**
 *
 */
void mad_remembered_settings_given(mad_remembered_settings *remembered,
                                   mad_bridge_id id) {
    const size_t at = place_of(remembered, id);
    if (at < remembered->count &&
        mad_same_bridge(remembered->cards[at].bridge, id)) {
        remembered->cards[at].give_back = false;
    }
}

/**
 *
 */
void mad_remembered_settings_begin_to_follow(
    mad_remembered_settings *remembered) {
    for (size_t i = 0; i < remembered->count; ++i) {
        remembered->cards[i].reported = false;
        remembered->cards[i].give_back = false;
    }
    for (size_t i = 0; i < MAD_PEERS_MAX; ++i) {
        remembered->compared[i].is_compared = false;
    }
}

/**
 * Finds what is remembered about a peer's entry of the list, after clearing it
 * if it is about another bridge, or another stay of the same one.
 *
 * @param remembered What is remembered.
 * @param peers The peers.
 * @param peer The peer, which is one of them.
 * @return The note.
 */
static mad_compared *note_of(mad_remembered_settings *remembered,
                             const mad_peers *peers, const mad_peer *peer) {
    mad_compared *note = &remembered->compared[peer - peers->list];
    if (!mad_same_bridge(note->bridge, peer->id) ||
        note->present_since.ns != peer->present_since.ns) {
        *note = (mad_compared){peer->id, peer->present_since, false};
    }
    return note;
}

/**
 * Whether a peer is behind: it has come from a state of a lesser kind than the
 * one that the coordinator holds, so that the settings of its card may have to
 * be given back.
 *
 * @internal
 * A state can also become chosen, or established, without being replaced. A
 * peer that has not heard of that yet is not behind in this sense: its card's
 * settings already belong to this state.
 *
 * @param world The bridge, which has to be the coordinator for this to hold.
 * @param peer The peer.
 * @return Whether it is.
 */
static bool is_behind(const mad_remembered_settings_world *world,
                      const mad_peer *peer) {
    const mad_state_version held = world->held->version;
    const mad_state_version theirs = peer->message.held;
    const bool is_same_state =
        held.generation == theirs.generation &&
        mad_same_bridge(held.coordinator, theirs.coordinator) &&
        held.session == theirs.session;
    return world->is_coordinator &&
           mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
           mad_same_bridge(peer->message.follows, world->own) &&
           !mad_state_version_is_none(theirs) && !is_same_state &&
           mad_sender_kind(&peer->message.sender) < world->kind;
}

/**
 * Notes that a card has to be given back its settings.
 *
 * @param entry What is remembered about it.
 * @param is_untouched Whether nobody has changed its volume and the like.
 */
static void begin_to_give_back(mad_remembered *entry, bool is_untouched) {
    // The first thing that is given back means that it is untouched no more.
    entry->give_all = is_untouched || (entry->give_back && entry->give_all);
    entry->give_back = true;
}

/**
 * @internal
 * What is remembered is only compared with the first message from a bridge that
 * has come from a lesser state. After that, it may be what that same bridge
 * said, which is no reason to undo a change.
 */
void mad_remembered_settings_hear(mad_remembered_settings *remembered,
                                  const mad_remembered_settings_world *world,
                                  const mad_peers *peers, const mad_peer *peer,
                                  mad_bridge_id follows) {
    const mad_bridge_message *message = &peer->message;
    const bool behind = is_behind(world, peer);
    mad_compared *note = note_of(remembered, peers, peer);
    note->is_compared = note->is_compared && behind;
    if (!message->sender.has_card || message->settings_lost ||
        message->card.contract == 0 || mad_bridge_id_is_none(follows) ||
        !mad_same_bridge(message->follows, follows)) {
        return;
    }
    const bool is_known =
        mad_remembered_settings_find(remembered, world, peer->id,
                                     message->card.id) != nullptr;
    mad_remembered *entry = find_or_add(remembered, world->held, peer->id);
    if (entry == nullptr) {
        return;
    }
    if (is_known && behind && !note->is_compared) {
        begin_to_give_back(entry, message->settings_untouched);
    }
    note->is_compared = behind;
    if (is_known && entry->give_back) {
        return;
    }
    entry->card_id = message->card.id;
    entry->reported = true;
    entry->give_back = false;
    entry->settings = message->settings;
}

/**
 * Whether the settings in a reply have to be given back to their card.
 *
 * @param world The bridge, which already holds the state in the reply.
 * @param peers The peers.
 * @param card The card, according to that state.
 * @param is_better Whether that state is of a better kind than the one it
 * replaced.
 * @param is_untouched Where to put whether nobody has changed the card's volume
 * and the like.
 * @return Whether they do.
 */
static bool is_owed(const mad_remembered_settings_world *world,
                    const mad_peers *peers, const mad_state_card *card,
                    bool is_better, bool *is_untouched) {
    if (mad_same_bridge(card->bridge, world->own)) {
        *is_untouched = world->card->own.untouched;
        return is_better && mad_card_knows_settings(world->card) &&
               world->card->identity.id == card->card.id;
    }
    const mad_peer *peer = mad_peers_get(peers, card->bridge);
    if (peer == nullptr || !is_behind(world, peer)) {
        return false;
    }
    *is_untouched = peer->message.settings_untouched;
    return peer->message.sender.has_card && !peer->message.settings_lost &&
           peer->message.card.id == card->card.id;
}

/**
 * Notes which peers are behind, so that what they say next is not taken for
 * what they said before. A coordinator gives back what a reply says, and
 * nothing else.
 *
 * @param remembered What is remembered.
 * @param world The bridge.
 * @param peers The peers.
 */
static void compare_peers(mad_remembered_settings *remembered,
                          const mad_remembered_settings_world *world,
                          const mad_peers *peers) {
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        note_of(remembered, peers, peer)->is_compared = is_behind(world, peer);
    }
}

/**
 * Finds the card that some settings are for, further along in a reply.
 *
 * @param reply The reply.
 * @param handle The card's handle.
 * @param next Where to look from, which is moved past the card.
 * @param card Where to put the card.
 * @return Whether it was found.
 */
static bool find_card(const mad_assembly *reply, mad_handle handle,
                      size_t *next, mad_state_card *card) {
    do {
        if (!mad_read_state_card(reply->bytes, reply->size, (*next)++, card)) {
            return false;
        }
    } while (card->handle.value != handle.value);
    return true;
}

/**
 * What is needed to take the settings from one reply.
 */
typedef struct reply_use {
    /** What is remembered. */
    mad_remembered_settings *remembered;

    /** The bridge that remembers. */
    const mad_remembered_settings_world *world;

    /** The peers. */
    const mad_peers *peers;

    /** Whether the state is of a better kind than the one it replaced. */
    bool is_better;
} reply_use;

/**
 * Takes the settings of one card from a reply.
 *
 * @param use What is needed.
 * @param card The card.
 * @param settings Its settings in the reply.
 */
static void take_settings(const reply_use *use, const mad_state_card *card,
                          const mad_card_settings *settings) {
    mad_remembered *entry =
        find_or_add(use->remembered, use->world->held, card->bridge);
    if (entry == nullptr) {
        return;
    }
    bool is_untouched = false;
    const bool owed =
        is_owed(use->world, use->peers, card, use->is_better, &is_untouched);
    if (owed || !entry->reported) {
        entry->card_id = card->card.id;
        entry->settings = *settings;
    }
    entry->give_back = false;
    if (owed) {
        begin_to_give_back(entry, is_untouched);
    }
}

/**
 * @internal
 * Both the cards and the settings entries are in order of bridge ID, so one
 * pass is enough.
 */
void mad_remembered_settings_take_reply(
    mad_remembered_settings *remembered,
    const mad_remembered_settings_world *world, const mad_peers *peers,
    const mad_assembly *reply, bool is_better) {
    compare_peers(remembered, world, peers);
    const reply_use use = {remembered, world, peers, is_better};
    mad_handle handle;
    mad_card_settings settings;
    mad_state_card card;
    size_t next = 0;
    for (size_t i = 0; mad_read_state_settings(reply->bytes, reply->size, i,
                                               &handle, &settings) &&
                       find_card(reply, handle, &next, &card);
         ++i) {
        take_settings(&use, &card, &settings);
    }
}

/**
 *
 */
void mad_remembered_settings_collect(const mad_remembered_settings *remembered,
                                     const mad_remembered_settings_world *world,
                                     mad_settings_list *list) {
    for (size_t i = 0; i < world->held->card_count; ++i) {
        const mad_state_card *card = &world->held->cards[i];
        list->of_card[i] = mad_remembered_settings_find(
            remembered, world, card->bridge, card->card.id);
    }
}

/**
 *
 */
void mad_remembered_settings_forget(mad_remembered_settings *remembered) {
    remembered->count = 0;
}

/**
 *
 */
void mad_remembered_settings_match_defaults(mad_remembered_settings *remembered,
                                            const mad_state *held) {
    if (!mad_defaults_are_used(held)) {
        return;
    }
    for (size_t i = 0; i < remembered->count; ++i) {
        mad_remembered *known = &remembered->cards[i];
        const mad_state_card *entry = mad_state_find_card(held, known->bridge);
        if (entry != nullptr && entry->card.id == known->card_id) {
            const mad_defaults wanted = mad_defaults_for(held, entry);
            known->settings.enable = wanted.enable;
            known->settings.input_enable = wanted.input_enable;
        }
    }
}
