#include "choice.h"

/** How often a bridge tells its new coordinator what it holds before it takes
 * a better state. Nobody replies to that, and a message can be lost. */
static constexpr uint8_t INTRODUCTIONS = 3;

/**
 * Finds the peer with the newest state of one kind, if it is newer than
 * another state.
 *
 * @param store The bridge's store.
 * @param peers The peers.
 * @param kind The kind.
 * @param than The version of the other state, or none.
 * @return The peer, or nullptr.
 */
static const mad_peer *find_newer(const mad_store *store,
                                  const mad_peers *peers, mad_state_kind kind,
                                  mad_state_version than) {
    const mad_peer *newest = nullptr;
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            !mad_peer_is_too_small(peers, mad_store_held(store), peer) &&
            mad_sender_kind(&peer->message.sender) == kind &&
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
 * @param store The bridge's store.
 * @param peers The peers.
 * @return The peer, or nullptr if none holds one.
 */
static const mad_peer *find_established(const mad_store *store,
                                        const mad_peers *peers) {
    const mad_state_version none = {};
    const mad_peer *untouched =
        find_newer(store, peers, MAD_KIND_UNTOUCHED, none);
    const mad_peer *chosen =
        find_newer(store, peers, MAD_KIND_CHOSEN,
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
 * @param store The coordinator's store, which has.
 * @param peers The peers.
 * @return Whether they all do.
 */
static bool fits_everyone(const mad_store *store, const mad_peers *peers) {
    const mad_assembly *arrived = &store->assembly;
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            peer->described &&
            !mad_peer_is_too_small(peers, mad_store_held(store), peer) &&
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
 * @param choice What the coordinator has decided.
 * @param store Its store, whose state is established.
 * @param peers The peers.
 * @return The peer, or nullptr if there is none.
 */
static const mad_peer *find_rival(const mad_choice *choice,
                                  const mad_store *store,
                                  const mad_peers *peers) {
    const mad_state_version none = {};
    const mad_state *held = mad_store_held(store);
    const mad_peer *rival = nullptr;
    if (!held->is_chosen) {
        rival = find_newer(store, peers, MAD_KIND_CHOSEN, none);
    } else if (choice->adopting) {
        rival = find_newer(store, peers, MAD_KIND_UNTOUCHED, held->version);
    }
    const bool has_lost =
        rival != nullptr &&
        mad_state_version_equal(rival->message.held, choice->turned_down);
    return has_lost ? nullptr : rival;
}

/**
 *
 */
mad_state_kind mad_choice_own_kind(const mad_store *store) {
    if (!mad_store_is_established(store)) {
        return MAD_KIND_NEW;
    }
    return mad_store_held(store)->is_chosen ? MAD_KIND_CHOSEN
                                            : MAD_KIND_UNTOUCHED;
}

/**
 * @internal
 * If a coordinator only heard of a follower that holds its own state already,
 * it would take the settings of the follower's card for the right ones. When a
 * new coordinator takes over the same system, the two states are of the same
 * kind, and nothing has to wait.
 */
bool mad_choice_introduces_itself(const mad_choice *choice,
                                  const mad_store *store,
                                  const mad_peers *peers,
                                  mad_bridge_id follows) {
    const mad_peer *coordinator = mad_peers_get(peers, follows);
    return coordinator != nullptr && choice->introductions < INTRODUCTIONS &&
           !mad_state_version_is_none(mad_store_held(store)->version) &&
           mad_choice_own_kind(store) <
               mad_sender_kind(&coordinator->announcement.sender);
}

/**
 *
 */
void mad_choice_introduced(mad_choice *choice) {
    if (choice->introductions < UINT8_MAX) {
        ++choice->introductions;
    }
}

/**
 *
 */
void mad_choice_begin_following(mad_choice *choice) {
    choice->introductions = 0;
}

/**
 *
 */
void mad_choice_begin_coordinating(mad_choice *choice) {
    const mad_state_version none = {};
    choice->adopting = true;
    choice->turned_down = none;
}

/**
 * Finds a peer whose state may have to replace the coordinator's own.
 *
 * @internal
 * Any established state replaces one that is not. Apart from that, a new
 * coordinator first looks for a newer state of the same kind as its own.
 *
 * @param choice What the coordinator has decided.
 * @param store Its store.
 * @param peers The peers.
 * @return The peer, or nullptr if there is none.
 */
static const mad_peer *find_better(const mad_choice *choice,
                                   const mad_store *store,
                                   const mad_peers *peers) {
    const mad_state *held = mad_store_held(store);
    const mad_state_kind own = mad_choice_own_kind(store);
    if (own == MAD_KIND_NEW) {
        const mad_peer *established = find_established(store, peers);
        if (established != nullptr) {
            return established;
        }
    }
    if (choice->adopting) {
        const mad_peer *newer = find_newer(store, peers, own, held->version);
        if (newer != nullptr) {
            return newer;
        }
    }
    return own == MAD_KIND_NEW ? nullptr : find_rival(choice, store, peers);
}

/**
 * @internal
 * If the peer follows another coordinator, one of the two is about to stop, and
 * a state of a better kind has to wait for that. If this coordinator took it
 * over and then stopped, nobody would know that its cards still have to be
 * given back their settings. If the other one has already gone, the peer will
 * soon say so.
 */
const mad_peer *mad_choice_find_state(const mad_choice *choice,
                                      const mad_store *store,
                                      const mad_peers *peers, mad_bridge_id own,
                                      bool link_up) {
    const mad_peer *holder =
        link_up ? find_better(choice, store, peers) : nullptr;
    const bool has_to_wait =
        holder != nullptr && mad_peer_is_elsewhere(holder, own) &&
        mad_sender_kind(&holder->message.sender) > mad_choice_own_kind(store);
    return has_to_wait ? nullptr : holder;
}

/**
 *
 */
bool mad_choice_takes_over(const mad_store *store, const mad_peers *peers) {
    const mad_state *held = mad_store_held(store);
    const mad_assembly *arrived = &store->assembly;
    if (!mad_store_is_established(store)) {
        return true;
    }
    const card_list own_cards = {.state = held};
    const card_list its_cards = {.arrived = arrived};
    const bool is_chosen =
        mad_state_data_is_chosen(arrived->bytes, arrived->size);
    if (is_chosen && !held->is_chosen) {
        return lists_all(&its_cards, &own_cards) && fits_everyone(store, peers);
    }
    return mad_state_version_newer(arrived->version, held->version) &&
           (is_chosen == held->is_chosen || !lists_all(&own_cards, &its_cards));
}

/**
 *
 */
void mad_choice_turn_down(mad_choice *choice, mad_state_version version) {
    choice->turned_down = version;
}

/**
 *
 */
bool mad_choice_is_adopting(const mad_choice *choice) {
    return choice->adopting;
}

/**
 *
 */
void mad_choice_stop_adopting(mad_choice *choice) { choice->adopting = false; }
