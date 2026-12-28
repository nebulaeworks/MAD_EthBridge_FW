#include "places.h"

#include "contract/registers.h"

/**
 * How large a system is, and how large it may become.
 */
typedef struct system_size {
    /** The smallest CAPACITY in it. */
    uint8_t capacity;

    /** Its bridges, including those of absent cards. */
    size_t bridges;

    /** Its cards, including absent ones. */
    size_t cards;

    /** Its routes. */
    size_t routes;
} system_size;

/**
 * Counts a bridge as part of a system.
 *
 * @param size The size of the system.
 * @param capacity The bridge's CAPACITY.
 */
static void let_in(system_size *size, uint8_t capacity) {
    ++size->bridges;
    if (capacity < size->capacity) {
        size->capacity = capacity;
    }
}

/**
 * Whether a peer has said enough to be given a place.
 *
 * @param peer The peer, or nullptr.
 * @return Whether it has.
 */
static bool is_described(const mad_peer *peer) {
    return peer != nullptr &&
           mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
           peer->described;
}

/**
 * Whether a peer already has a card in the system, so that it comes before
 * any that do not.
 *
 * @param state The state.
 * @param message What the peer says.
 * @return Whether it does.
 */
static bool is_member(const mad_state *state,
                      const mad_bridge_message *message) {
    const mad_state_card *entry =
        mad_state_find_card(state, message->sender.id);
    return message->sender.has_card && entry != nullptr && entry->present &&
           !mad_message_is_listed_too_small(entry, message) &&
           mad_capacity_allows(message->abilities.capacity, 0,
                               state->card_count, state->route_count);
}

/**
 * Counts the bridges of absent cards, which may come back.
 *
 * @param peers The peers.
 * @param own The coordinator's own ID.
 * @param state The state.
 * @param size The size of the system.
 */
static void count_absent(const mad_peers *peers, mad_bridge_id own,
                         const mad_state *state, system_size *size) {
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        const uint8_t capacity = entry->abilities.capacity;
        if (!mad_same_bridge(entry->bridge, own) &&
            !is_described(mad_peers_get(peers, entry->bridge)) &&
            (entry->faults & (1U << (unsigned)MAD_FAULT_VERSION)) == 0 &&
            mad_capacity_allows(capacity, size->bridges + 1, size->cards,
                                size->routes)) {
            let_in(size, capacity);
        }
    }
}

/**
 * Whether enough is known about a card to list it: what it is, or that it
 * has a fault.
 *
 * @param message What its bridge says.
 * @return Whether there is.
 */
static bool is_known(const mad_bridge_message *message) {
    return message->card.contract != 0 || message->faults != 0;
}

/**
 * Finds a place for the coordinator's own card.
 *
 * @param own What the coordinator says about itself.
 * @param state The state.
 * @param size The size of the system, which already counts the coordinator.
 * @return The place.
 */
static mad_place place_own_card(const mad_bridge_message *own,
                                const mad_state *state, system_size *size) {
    if (!own->sender.has_card ||
        mad_state_find_card(state, own->sender.id) != nullptr) {
        return MAD_PLACE_IN;
    }
    if (!mad_capacity_allows(size->capacity, 0, size->cards + 1,
                             size->routes)) {
        return MAD_PLACE_LEFT_OUT;
    }
    if (!is_known(own)) {
        return MAD_PLACE_UNDECIDED;
    }
    ++size->cards;
    return MAD_PLACE_IN;
}

/**
 * Finds a place for a peer that has no card in the system yet.
 *
 * @internal
 * A card whose bridge is too small takes up an entry, but its bridge does
 * not count.
 *
 * @param message What the peer says.
 * @param state The state.
 * @param size The size of the system.
 * @return The place.
 */
static mad_place place_newcomer(const mad_bridge_message *message,
                                const mad_state *state, system_size *size) {
    const uint8_t capacity = message->abilities.capacity;
    const bool is_listed =
        mad_state_find_card(state, message->sender.id) != nullptr;
    const size_t cards =
        size->cards + (message->sender.has_card && !is_listed ? 1 : 0);
    const bool too_small =
        !mad_capacity_allows(capacity, size->bridges + 1, cards, size->routes);
    if (!mad_capacity_allows(size->capacity, too_small ? 0 : size->bridges + 1,
                             cards, size->routes)) {
        // Without an entry it can't be given a fault.
        return is_listed ? MAD_PLACE_TOO_SMALL : MAD_PLACE_LEFT_OUT;
    }
    if (message->sender.has_card && !is_listed && !is_known(message)) {
        return MAD_PLACE_UNDECIDED;
    }
    size->cards = cards;
    if (too_small) {
        return MAD_PLACE_TOO_SMALL;
    }
    let_in(size, capacity);
    return MAD_PLACE_IN;
}

/**
 * Finds a place for a bridge that speaks another version. Its card takes up an
 * entry, so that it can be given a fault, but the bridge does not count.
 *
 * @param sender What the bridge says about itself.
 * @param state The state.
 * @param size The size of the system.
 * @return The place.
 */
static mad_place place_foreigner(const mad_sender *sender,
                                 const mad_state *state, system_size *size) {
    if (sender->has_card && mad_state_find_card(state, sender->id) == nullptr) {
        if (!mad_capacity_allows(size->capacity, 0, size->cards + 1,
                                 size->routes)) {
            return MAD_PLACE_LEFT_OUT;
        }
        ++size->cards;
    }
    return MAD_PLACE_TOO_SMALL;
}

/**
 * Lets in the bridges whose cards are listed and present, and gives every
 * other peer no place yet.
 *
 * @param notes The notes, in which the places are kept.
 * @param peers The peers.
 * @param state The state.
 * @param size The size of the system, which this adds the bridges to.
 */
static void admit_members(mad_note *notes, const mad_peers *peers,
                          const mad_state *state, system_size *size) {
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        mad_note *note = mad_notes_of(notes, peers, peer);
        note->place = MAD_PLACE_UNDECIDED;
        if (is_described(peer) && is_member(state, &peer->message)) {
            note->place = MAD_PLACE_IN;
            let_in(size, peer->message.abilities.capacity);
        }
    }
}

/**
 * Gives a place to the peers that have none yet, and to those that speak
 * another version.
 *
 * @param notes The notes, in which the places are kept.
 * @param peers The peers.
 * @param state The state.
 * @param size The size of the system, which this adds to.
 */
static void place_others(mad_note *notes, const mad_peers *peers,
                         const mad_state *state, system_size *size) {
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        mad_note *note = mad_notes_of(notes, peers, peer);
        if (is_described(peer) && note->place == MAD_PLACE_UNDECIDED) {
            note->place = place_newcomer(&peer->message, state, size);
        }
    }
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_OTHER_VERSION)) {
            mad_note *note = mad_notes_of(notes, peers, peer);
            note->place = place_foreigner(&peer->message.sender, state, size);
        }
    }
}

/**
 * @internal
 * Bridges whose cards are listed come first, whether or not they are there,
 * so that one that joins never pushes out another.
 */
void mad_places_assign(mad_places *places, mad_note *notes,
                       const mad_peers *peers, const mad_state *state,
                       const mad_bridge_message *own) {
    system_size size = {.capacity = own->abilities.capacity,
                        .bridges = 1,
                        .cards = state->card_count,
                        .routes = state->route_count};
    admit_members(notes, peers, state, &size);
    count_absent(peers, own->sender.id, state, &size);
    places->own = place_own_card(own, state, &size);
    place_others(notes, peers, state, &size);
    places->capacity = size.capacity;
}

/**
 *
 */
mad_place mad_places_own(const mad_places *places) { return places->own; }

/**
 *
 */
uint8_t mad_places_capacity(const mad_places *places) {
    return places->capacity;
}
