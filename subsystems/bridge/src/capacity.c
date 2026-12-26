#include "base/registers.h"
#include "internal.h"

/**
 * Whether the coordinator has listed a card with a fault because its bridge
 * is too small. The card's own bridge does not report that fault, unless the
 * card has it as well.
 *
 * @param entry The card's entry.
 * @param message What its bridge says.
 * @return Whether that is so.
 */
static bool is_listed_as_too_small(const mad_state_card *entry,
                                   const mad_bridge_message *message) {
    const unsigned fault = 1U << (unsigned)MAD_FAULT_VERSION;
    return (entry->faults & fault) != 0 && (message->faults & fault) == 0;
}

/**
 * How many bridges can be heard, including the one that is listening.
 *
 * @param bridge The bridge that is listening.
 * @return The number of bridges.
 */
static size_t count_bridges(const mad_bridge *bridge) {
    size_t count = 1;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        count += mad_peer_counts(&bridge->peers.list[i]) ? 1 : 0;
    }
    return count;
}

/**
 * Whether a bridge is too small, going by the state that another one holds.
 *
 * @internal
 * If the state fits, what the coordinator has said about the bridge only
 * holds for as long as there are too many bridges. Otherwise, bridges that
 * are left behind on their own might never have a coordinator again.
 *
 * @param holder The bridge that holds the state.
 * @param message What the bridge in question says.
 * @return Whether it is.
 */
static bool is_too_small(const mad_bridge *holder,
                         const mad_bridge_message *message) {
    const mad_state *held = mad_store_held(&holder->store);
    const uint8_t capacity = message->abilities.capacity;
    if (!mad_capacity_allows(capacity, 0, held->card_count,
                             held->route_count)) {
        return true;
    }
    const mad_state_card *entry = mad_state_find_card(held, message->sender.id);
    return entry != nullptr && is_listed_as_too_small(entry, message) &&
           !mad_capacity_allows(capacity, count_bridges(holder), 0, 0);
}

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
    return peer != nullptr && mad_peer_counts(peer) && peer->described;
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
           !is_listed_as_too_small(entry, message) &&
           mad_capacity_allows(message->abilities.capacity, 0,
                               state->card_count, state->route_count);
}

/**
 * Counts the bridges of absent cards, which may come back.
 *
 * @param bridge The coordinator.
 * @param state The state.
 * @param size The size of the system.
 */
static void count_absent(const mad_bridge *bridge, const mad_state *state,
                         system_size *size) {
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        const uint8_t capacity = entry->abilities.capacity;
        if (!mad_same_bridge(entry->bridge, bridge->config.id) &&
            !is_described(mad_peers_get(&bridge->peers, entry->bridge)) &&
            (entry->faults & (1U << (unsigned)MAD_FAULT_VERSION)) == 0 &&
            mad_capacity_allows(capacity, size->bridges + 1, size->cards,
                                size->routes)) {
            let_in(size, capacity);
        }
    }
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
    if (!mad_card_is_known(own)) {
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
    if (message->sender.has_card && !is_listed && !mad_card_is_known(message)) {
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
 *
 */
bool mad_card_is_known(const mad_bridge_message *message) {
    return message->card.contract != 0 || message->faults != 0;
}

/**
 * @internal
 * Bridges whose cards are listed come first, whether or not they are there,
 * so that one that joins never pushes out another.
 */
void mad_capacity_assign_places(mad_bridge *bridge, const mad_state *state) {
    const mad_bridge_message own = mad_bridge_describe(bridge);
    system_size size = {.capacity = own.abilities.capacity,
                        .bridges = 1,
                        .cards = state->card_count,
                        .routes = state->route_count};
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        peer->place = MAD_PLACE_UNDECIDED;
        if (is_described(peer) && is_member(state, &peer->message)) {
            peer->place = MAD_PLACE_IN;
            let_in(&size, peer->message.abilities.capacity);
        }
    }
    count_absent(bridge, state, &size);
    bridge->coordination.coordinator.own_place =
        place_own_card(&own, state, &size);
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        if (is_described(peer) && peer->place == MAD_PLACE_UNDECIDED) {
            peer->place = place_newcomer(&peer->message, state, &size);
        }
    }
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_is_foreign(peer)) {
            peer->place = place_foreigner(&peer->message.sender, state, &size);
        }
    }
    bridge->coordination.coordinator.capacity = size.capacity;
}

/**
 *
 */
bool mad_peer_is_too_small(const mad_bridge *bridge, const mad_peer *peer) {
    return peer->described && is_too_small(bridge, &peer->message);
}

/**
 * @internal
 * A state that was too large only matters while there is a bridge that holds
 * it, or one that came after it. While there is a coordinator, what it says
 * counts, because it knows of more bridges, such as those of absent cards.
 */
bool mad_bridge_is_too_small(const mad_bridge *bridge) {
    if (mad_bridge_is_coordinator(bridge)) {
        return false;
    }
    const mad_state_version unfit = bridge->coordination.unfit;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (!mad_state_version_is_none(unfit) && mad_peer_counts(peer) &&
            !mad_state_version_newer(unfit, peer->message.held)) {
            return true;
        }
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(&bridge->store), own.sender.id);
    if (!mad_bridge_id_is_none(bridge->coordination.follows) &&
        entry != nullptr && is_listed_as_too_small(entry, &own)) {
        return true;
    }
    return is_too_small(bridge, &own);
}
