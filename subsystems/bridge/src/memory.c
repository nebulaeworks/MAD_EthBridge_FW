#include <string.h>

#include "internal.h"

/**
 * Finds where a bridge's card is remembered, or would have to be.
 *
 * @param memory What is remembered.
 * @param bridge The bridge.
 * @return The place of the first entry whose bridge ID is not lower.
 */
static size_t place_of(const mad_memory *memory, mad_bridge_id bridge) {
    size_t low = 0;
    size_t high = memory->count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (mad_bridge_id_compare(memory->cards[middle].bridge, bridge) < 0) {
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
 * @param bridge The bridge that remembers.
 * @return Whether there is room now. There is, unless every card that is
 * remembered is listed.
 */
static bool make_room(mad_bridge *bridge) {
    mad_memory *memory = &bridge->memory;
    if (memory->count < MAD_CARDS_MAX) {
        return true;
    }
    const mad_state *held = mad_store_held(&bridge->store);
    size_t at = 0;
    while (at < memory->count &&
           mad_state_find_card(held, memory->cards[at].bridge) != nullptr) {
        ++at;
    }
    if (at == memory->count) {
        return false;
    }
    --memory->count;
    for (; at < memory->count; ++at) {
        memory->cards[at] = memory->cards[at + 1];
    }
    return true;
}

/**
 * Finds the entry for a bridge's card, or adds one.
 *
 * @param bridge The bridge that remembers.
 * @param id The card's bridge.
 * @return The entry, or nullptr if there is no room.
 */
static mad_remembered *find_or_add(mad_bridge *bridge, mad_bridge_id id) {
    mad_memory *memory = &bridge->memory;
    size_t at = place_of(memory, id);
    if (at < memory->count && mad_same_bridge(memory->cards[at].bridge, id)) {
        return &memory->cards[at];
    }
    if (!make_room(bridge)) {
        return nullptr;
    }
    at = place_of(memory, id);
    for (size_t i = memory->count; i > at; --i) {
        memory->cards[i] = memory->cards[i - 1];
    }
    ++memory->count;
    memset(&memory->cards[at], 0, sizeof memory->cards[at]);
    memory->cards[at].bridge = id;
    return &memory->cards[at];
}

/**
 *
 */
const mad_card_settings *mad_memory_find(const mad_bridge *bridge,
                                         mad_bridge_id id, uint16_t card_id) {
    const mad_card *own = &bridge->card;
    if (mad_same_bridge(id, bridge->config.id) &&
        mad_card_knows_settings(own) && own->own.card_id == card_id) {
        return &own->own.values;
    }
    const mad_memory *memory = &bridge->memory;
    const size_t at = place_of(memory, id);
    const bool is_known = at < memory->count &&
                          mad_same_bridge(memory->cards[at].bridge, id) &&
                          memory->cards[at].card_id == card_id;
    return is_known ? &memory->cards[at].settings : nullptr;
}

/**
 *
 */
const mad_remembered *mad_memory_find_gift(const mad_bridge *bridge,
                                           mad_bridge_id id, uint16_t card_id) {
    const mad_memory *memory = &bridge->memory;
    const size_t at = place_of(memory, id);
    const bool is_due =
        at < memory->count && mad_same_bridge(memory->cards[at].bridge, id) &&
        memory->cards[at].card_id == card_id && memory->cards[at].give_back;
    return is_due ? &memory->cards[at] : nullptr;
}

/**
 *
 */
void mad_memory_given(mad_bridge *bridge, mad_bridge_id id) {
    mad_memory *memory = &bridge->memory;
    const size_t at = place_of(memory, id);
    if (at < memory->count && mad_same_bridge(memory->cards[at].bridge, id)) {
        memory->cards[at].give_back = false;
    }
}

/**
 *
 */
void mad_memory_begin_to_follow(mad_bridge *bridge) {
    for (size_t i = 0; i < bridge->memory.count; ++i) {
        bridge->memory.cards[i].reported = false;
        bridge->memory.cards[i].give_back = false;
    }
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        bridge->peers.list[i].is_compared = false;
    }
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
void mad_memory_hear(mad_bridge *bridge, mad_peer *peer) {
    const mad_bridge_message *message = &peer->message;
    const mad_bridge_id follows = bridge->coordination.follows;
    const bool is_behind = mad_choice_is_behind(bridge, peer);
    peer->is_compared = peer->is_compared && is_behind;
    if (!message->sender.has_card || message->settings_lost ||
        message->card.contract == 0 || mad_bridge_id_is_none(follows) ||
        !mad_same_bridge(message->follows, follows)) {
        return;
    }
    const bool is_known =
        mad_memory_find(bridge, peer->id, message->card.id) != nullptr;
    mad_remembered *entry = find_or_add(bridge, peer->id);
    if (entry == nullptr) {
        return;
    }
    if (is_known && is_behind && !peer->is_compared) {
        begin_to_give_back(entry, message->settings_untouched);
    }
    peer->is_compared = is_behind;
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
 * @param bridge The bridge, which already holds the state in the reply.
 * @param card The card, according to that state.
 * @param is_better Whether that state is of a better kind than the one it
 * replaced.
 * @param is_untouched Where to put whether nobody has changed the card's volume
 * and the like.
 * @return Whether they do.
 */
static bool is_owed(const mad_bridge *bridge, const mad_state_card *card,
                    bool is_better, bool *is_untouched) {
    if (mad_same_bridge(card->bridge, bridge->config.id)) {
        *is_untouched = bridge->card.own.untouched;
        return is_better && mad_card_knows_settings(&bridge->card) &&
               bridge->card.identity.id == card->card.id;
    }
    const mad_peer *peer = mad_peers_get(&bridge->peers, card->bridge);
    if (peer == nullptr || !mad_choice_is_behind(bridge, peer)) {
        return false;
    }
    *is_untouched = peer->message.settings_untouched;
    return peer->message.sender.has_card && !peer->message.settings_lost &&
           peer->message.card.id == card->card.id;
}

/**
 * @internal
 * Both the cards and the settings entries are in order of bridge ID, so one
 * pass is enough.
 */
void mad_memory_take_reply(mad_bridge *bridge, bool is_better) {
    const mad_assembly *reply = &bridge->store.assembly;
    // A coordinator gives back what the reply says, and nothing else.
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        peer->is_compared = mad_choice_is_behind(bridge, peer);
    }
    mad_handle handle;
    mad_card_settings settings;
    size_t next = 0;
    for (size_t i = 0; mad_read_state_settings(reply->bytes, reply->size, i,
                                               &handle, &settings);
         ++i) {
        mad_state_card card;
        do {
            if (!mad_read_state_card(reply->bytes, reply->size, next++,
                                     &card)) {
                return;
            }
        } while (card.handle.value != handle.value);
        mad_remembered *entry = find_or_add(bridge, card.bridge);
        if (entry == nullptr) {
            continue;
        }
        bool is_untouched = false;
        const bool owed = is_owed(bridge, &card, is_better, &is_untouched);
        if (owed || !entry->reported) {
            entry->card_id = card.card.id;
            entry->settings = settings;
        }
        entry->give_back = false;
        if (owed) {
            begin_to_give_back(entry, is_untouched);
        }
    }
}

/**
 *
 */
void mad_memory_list(const mad_bridge *bridge, mad_settings_list *list) {
    const mad_state *held = mad_store_held(&bridge->store);
    for (size_t i = 0; i < held->card_count; ++i) {
        const mad_state_card *card = &held->cards[i];
        list->of_card[i] = mad_memory_find(bridge, card->bridge, card->card.id);
    }
}
