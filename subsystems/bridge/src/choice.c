#include "internal.h"

/** How often a bridge tells its new coordinator what it holds before it takes
 * a better state. Nobody replies to that, and a message can be lost. */
static constexpr uint8_t INTRODUCTIONS = 3;

/**
 * What kind of state a peer holds.
 *
 * @param sender What the peer says about itself.
 * @return The kind, if it holds one.
 */
static mad_state_kind kind_of(const mad_sender *sender) {
    if (sender->state_is_new) {
        return MAD_KIND_NEW;
    }
    return sender->state_is_chosen ? MAD_KIND_CHOSEN : MAD_KIND_UNTOUCHED;
}

/**
 * Finds the peer with the newest state of one kind, if it is newer than
 * another state.
 *
 * @param bridge The bridge.
 * @param kind The kind.
 * @param than The version of the other state, or none.
 * @return The peer, or nullptr.
 */
static const mad_peer *find_newer(const mad_bridge *bridge, mad_state_kind kind,
                                  mad_state_version than) {
    const mad_peer *newest = nullptr;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_counts(peer) && !mad_peer_is_too_small(bridge, peer) &&
            kind_of(&peer->message.sender) == kind &&
            mad_state_version_newer(peer->message.held, than)) {
            newest = peer;
            than = peer->message.held;
        }
    }
    return newest;
}

/**
 * Finds the peer with the newest established state, chosen or not.
 *
 * @param bridge The bridge.
 * @return The peer, or nullptr if none holds one.
 */
static const mad_peer *find_established(const mad_bridge *bridge) {
    const mad_state_version none = {};
    const mad_peer *untouched = find_newer(bridge, MAD_KIND_UNTOUCHED, none);
    const mad_peer *chosen =
        find_newer(bridge, MAD_KIND_CHOSEN,
                   untouched != nullptr ? untouched->message.held : none);
    return chosen != nullptr ? chosen : untouched;
}

/**
 * The cards of a state, which has either been read or is still as it
 * arrived. Reading it would take as much memory again.
 */
typedef struct card_list {
    /** The state, or nullptr if it has not been read. */
    const mad_state *state;

    /** The state as it arrived. Not used if it has been read. */
    const mad_assembly *arrived;
} card_list;

/**
 * Looks up a card by its place in a list.
 *
 * @param list The list.
 * @param index Its place, from 0.
 * @param card Where to put the card.
 * @return Whether the list is that long.
 */
static bool get_card(const card_list *list, size_t index,
                     mad_state_card *card) {
    if (list->state == nullptr) {
        return mad_read_state_card(list->arrived->bytes, list->arrived->size,
                                   index, card);
    }
    if (index >= list->state->card_count) {
        return false;
    }
    *card = list->state->cards[index];
    return true;
}

/**
 * Whether a chosen state lists every card that is there, according to another
 * state. Any that it does not list would fall silent.
 *
 * @internal
 * Both lists are in order of bridge ID, so one pass is enough.
 *
 * @param chosen The cards of the chosen state.
 * @param other The cards of the other one.
 * @return Whether it does.
 */
static bool lists_all(const card_list *chosen, const card_list *other) {
    size_t next = 0;
    mad_state_card needed;
    for (size_t i = 0; get_card(other, i, &needed); ++i) {
        if (!needed.present || needed.card.contract == 0) {
            continue;
        }
        mad_state_card found;
        int order = -1;
        while (order < 0 && get_card(chosen, next, &found)) {
            order = mad_bridge_id_compare(found.bridge, needed.bridge);
            next += order <= 0 ? 1 : 0;
        }
        if (order != 0 || found.card.id != needed.card.id) {
            return false;
        }
    }
    return true;
}

/**
 * Whether every bridge in the system has room for the state that has
 * arrived.
 *
 * @param bridge The coordinator, which has.
 * @return Whether they all do.
 */
static bool fits_everyone(const mad_bridge *bridge) {
    const mad_assembly *arrived = &bridge->store.assembly;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_counts(peer) && peer->described &&
            !mad_peer_is_too_small(bridge, peer) &&
            !mad_state_data_fits(arrived->bytes, arrived->size,
                                 peer->message.abilities.capacity)) {
            return false;
        }
    }
    return true;
}

/**
 * Finds a peer whose state has to be compared with the coordinator's own,
 * because only one of the two is chosen.
 *
 * @param bridge The coordinator, whose state is established.
 * @return The peer, or nullptr if there is none.
 */
static const mad_peer *find_rival(const mad_bridge *bridge) {
    const mad_state_version none = {};
    const mad_state *held = mad_store_held(&bridge->store);
    const mad_coordinator *coordinator = &bridge->coordination.coordinator;
    const mad_peer *rival = nullptr;
    if (!held->is_chosen) {
        rival = find_newer(bridge, MAD_KIND_CHOSEN, none);
    } else if (coordinator->adopting) {
        rival = find_newer(bridge, MAD_KIND_UNTOUCHED, held->version);
    }
    const bool has_lost =
        rival != nullptr &&
        mad_state_version_equal(rival->message.held, coordinator->turned_down);
    return has_lost ? nullptr : rival;
}

/**
 *
 */
mad_state_kind mad_choice_own_kind(const mad_bridge *bridge) {
    if (!mad_store_is_established(&bridge->store)) {
        return MAD_KIND_NEW;
    }
    return mad_store_held(&bridge->store)->is_chosen ? MAD_KIND_CHOSEN
                                                     : MAD_KIND_UNTOUCHED;
}

/**
 * @internal
 * A state can also become chosen, or established, without being replaced. A
 * peer that has not heard of that yet is not behind in this sense: its card's
 * settings already belong to this state.
 */
bool mad_choice_is_behind(const mad_bridge *bridge, const mad_peer *peer) {
    const mad_state_version held = mad_store_held(&bridge->store)->version;
    const mad_state_version theirs = peer->message.held;
    const bool is_same_state =
        held.generation == theirs.generation && mad_same_origin(held, theirs);
    return mad_bridge_is_coordinator(bridge) && mad_peer_counts(peer) &&
           mad_same_bridge(peer->message.follows, bridge->config.id) &&
           !mad_state_version_is_none(theirs) && !is_same_state &&
           kind_of(&peer->message.sender) < mad_choice_own_kind(bridge);
}

/**
 * @internal
 * If a coordinator only heard of a follower that holds its own state already,
 * it would take the settings of the follower's card for the right ones. When a
 * new coordinator takes over the same system, the two states are of the same
 * kind, and nothing has to wait.
 */
bool mad_choice_introduces_itself(const mad_bridge *bridge) {
    const mad_coordination *coordination = &bridge->coordination;
    const mad_peer *coordinator =
        mad_peers_get(&bridge->peers, coordination->follows);
    return coordinator != nullptr &&
           coordination->introductions < INTRODUCTIONS &&
           !mad_state_version_is_none(
               mad_store_held(&bridge->store)->version) &&
           mad_choice_own_kind(bridge) <
               kind_of(&coordinator->announcement.sender);
}

/**
 * Finds a peer whose state may have to replace the coordinator's own.
 *
 * @internal
 * Any established state replaces one that is not. Apart from that, a new
 * coordinator first looks for a newer state of the same kind as its own.
 *
 * @param bridge The coordinator.
 * @return The peer, or nullptr if there is none.
 */
static const mad_peer *find_better(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    const mad_state_kind own = mad_choice_own_kind(bridge);
    if (own == MAD_KIND_NEW) {
        const mad_peer *established = find_established(bridge);
        if (established != nullptr) {
            return established;
        }
    }
    if (bridge->coordination.coordinator.adopting) {
        const mad_peer *newer = find_newer(bridge, own, held->version);
        if (newer != nullptr) {
            return newer;
        }
    }
    return own == MAD_KIND_NEW ? nullptr : find_rival(bridge);
}

/**
 * @internal
 * If the peer follows another coordinator, one of the two is about to stop, and
 * a state of a better kind has to wait for that. If this coordinator took it
 * over and then stopped, nobody would know that its cards still have to be
 * given back their settings. If the other one has already gone, the peer will
 * soon say so.
 */
const mad_peer *mad_choice_find_state(const mad_bridge *bridge) {
    const mad_peer *holder = bridge->link_up ? find_better(bridge) : nullptr;
    const bool has_to_wait =
        holder != nullptr && mad_peer_is_elsewhere(holder, bridge->config.id) &&
        kind_of(&holder->message.sender) > mad_choice_own_kind(bridge);
    return has_to_wait ? nullptr : holder;
}

/**
 *
 */
bool mad_choice_takes_over(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    const mad_assembly *arrived = &bridge->store.assembly;
    if (!mad_store_is_established(&bridge->store)) {
        return true;
    }
    const card_list own_cards = {.state = held};
    const card_list its_cards = {.arrived = arrived};
    const bool is_chosen =
        mad_state_data_is_chosen(arrived->bytes, arrived->size);
    if (is_chosen && !held->is_chosen) {
        return lists_all(&its_cards, &own_cards) && fits_everyone(bridge);
    }
    return mad_state_version_newer(arrived->version, held->version) &&
           (is_chosen == held->is_chosen || !lists_all(&own_cards, &its_cards));
}
