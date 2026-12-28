#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "parts.h"
#include "rules/routes.h"

/** How long no new bridge may appear before startup is complete. */
static constexpr uint64_t ARRIVALS_END = 3 * MAD_SECOND;

/** The longest that startup waits for bridges to synchronise. */
static constexpr uint64_t SYNCHRONISE_LIMIT = 10 * MAD_SECOND;

/** How long a new coordinator waits to hear a bridge that the state lists,
 * before it treats that bridge's card as removed. */
static constexpr uint64_t ABSENCE_LIMIT = 3 * MAD_SECOND;

/**
 * Looks up a card's entry in order to change it.
 *
 * @param state The state.
 * @param bridge The card's bridge.
 * @return The entry, or nullptr if there is none.
 */
static mad_state_card *find_entry(mad_state *state, mad_bridge_id bridge) {
    for (size_t i = 0; i < state->card_count; ++i) {
        if (mad_same_bridge(state->cards[i].bridge, bridge)) {
            return &state->cards[i];
        }
    }
    return nullptr;
}

/**
 * Whether a handle stands for a card or for the Host.
 *
 * @param state The state.
 * @param handle The handle.
 * @return Whether it is taken.
 */
static bool is_taken(const mad_state *state, mad_handle handle) {
    if (handle.value == MAD_HOST_HANDLE) {
        return true;
    }
    for (size_t i = 0; i < state->card_count; ++i) {
        if (state->cards[i].handle.value == handle.value) {
            return true;
        }
    }
    return false;
}

/**
 * Picks the lowest handle that no card has.
 *
 * @internal
 * A card's entry stays for as long as the system runs, so this never gives
 * away the handle of a card that has gone. There are far more handles than
 * entries, so it always finds one.
 *
 * @param state The state.
 * @return The handle.
 */
static mad_handle free_handle(const mad_state *state) {
    mad_handle handle = {1};
    while (is_taken(state, handle)) {
        ++handle.value;
    }
    return handle;
}

/**
 * Adds an entry for a card, in order of bridge ID.
 *
 * @param state The state.
 * @param bridge The card's bridge.
 * @return The entry, or nullptr if there is no room.
 */
static mad_state_card *add_entry(mad_state *state, mad_bridge_id bridge) {
    if (state->card_count == MAD_CARDS_MAX) {
        return nullptr;
    }
    const mad_handle handle = free_handle(state);
    size_t at = state->card_count;
    while (at > 0 &&
           mad_bridge_id_compare(state->cards[at - 1].bridge, bridge) > 0) {
        state->cards[at] = state->cards[at - 1];
        --at;
    }
    ++state->card_count;
    mad_state_card *entry = &state->cards[at];
    memset(entry, 0, sizeof *entry);
    entry->bridge = bridge;
    entry->handle = handle;
    return entry;
}

/**
 * Marks a card as absent.
 *
 * @param entry The card's entry.
 * @return Whether that changed anything.
 */
static bool mark_absent(mad_state_card *entry) {
    const bool changed = entry->present;
    entry->present = false;
    entry->ready = false;
    entry->faults = 0;
    return changed;
}

/**
 * Lists a card that is not listed yet, if there is room for it.
 *
 * @param state The state.
 * @param bridge The card's bridge.
 * @param place The bridge's place in the system.
 * @return The new entry, or nullptr if the card does not get one.
 */
static mad_state_card *list_card(mad_state *state, mad_bridge_id bridge,
                                 mad_place place) {
    if (place != MAD_PLACE_IN && place != MAD_PLACE_TOO_SMALL) {
        return nullptr;
    }
    return add_entry(state, bridge);
}

/**
 * Takes what a card says about what it is.
 *
 * @param state The state.
 * @param entry The card's entry, as it is.
 * @param message What the bridge says.
 * @param updated The entry as it is to be.
 * @return Whether the card is a new one.
 */
static bool take_identity(mad_state *state, const mad_state_card *entry,
                          const mad_bridge_message *message,
                          mad_state_card *updated) {
    const bool is_new =
        entry->card.contract == 0 || entry->card.id != message->card.id;
    if (is_new) {
        // If there was a card before, a different one has taken its place.
        mad_routes_drop_card(state, entry->handle);
        updated->size_request = 0;
        updated->size_in_use = 0;
    }
    updated->card = message->card;
    return is_new;
}

/**
 * Takes what a bridge says about the state of its card.
 *
 * @param updated The entry as it is to be.
 * @param message What the bridge says.
 * @param place The bridge's place in the system.
 */
static void take_status(mad_state_card *updated,
                        const mad_bridge_message *message, mad_place place) {
    updated->abilities = message->abilities;
    // This one is not up to the card's bridge, see mad_roster_show_faults().
    const unsigned no_stream = 1U << (unsigned)MAD_FAULT_NO_STREAM;
    updated->faults = (uint16_t)((message->faults & ~no_stream) |
                                 (updated->faults & no_stream));
    if (place == MAD_PLACE_TOO_SMALL) {
        updated->faults |= (uint16_t)(1U << (unsigned)MAD_FAULT_VERSION);
    }
    updated->restarts = message->restarts;
    updated->present = true;
    updated->ready = (message->status & MAD_STATUS_READY) != 0;
}

/**
 * Brings the card list up to date with what one bridge says.
 *
 * @internal
 * A card's identity is all zeros until it answers, but its contract version
 * never is after that. A card that never answers is listed too, once it is
 * reported as a fault, so that controllers can see it.
 *
 * @param state The state.
 * @param message What the bridge says.
 * @param place The bridge's place in the system.
 * @param is_newcomer Set if the card has not been in the system before.
 * @return Whether anything changed.
 */
static bool update_card(mad_state *state, const mad_bridge_message *message,
                        mad_place place, bool *is_newcomer) {
    mad_state_card *entry = find_entry(state, message->sender.id);
    if (!message->sender.has_card) {
        return entry != nullptr && mark_absent(entry);
    }
    if (entry == nullptr) {
        entry = list_card(state, message->sender.id, place);
    }
    if (entry == nullptr) {
        return false;
    }

    mad_state_card updated = *entry;
    if (message->card.contract != 0) {
        *is_newcomer |= take_identity(state, entry, message, &updated);
    }
    take_status(&updated, message, place);
    if (mad_state_card_equal(&updated, entry)) {
        return false;
    }
    *entry = updated;
    return true;
}

/**
 * Shows in HOST_STATUS whether any card has been left out.
 *
 * @param state The state.
 * @param left_out Whether any has.
 * @return Whether that changed anything.
 */
static bool show_full(mad_state *state, bool left_out) {
    const uint16_t before = state->host_status;
    state->host_status = (uint16_t)((before & ~(unsigned)MAD_HOST_FULL) |
                                    (left_out ? MAD_HOST_FULL : 0));
    return state->host_status != before;
}

/**
 * Marks the cards of bridges that have not been heard since the coordinator
 * began as absent.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param state The state to change.
 * @return Whether anything changed.
 */
static bool mark_silent(const mad_coordinator *coordinator,
                        const mad_coordinator_world *world, mad_state *state) {
    if (!mad_instant_reached(
            mad_instant_after(coordinator->since, ABSENCE_LIMIT), world->now)) {
        return false;
    }
    bool changed = false;
    for (size_t i = 0; i < state->card_count; ++i) {
        mad_state_card *entry = &state->cards[i];
        const mad_peer *peer = mad_peers_get(world->peers, entry->bridge);
        if (!mad_same_bridge(entry->bridge,
                             world->remembered_settings_world.own) &&
            (peer == nullptr || !peer->present)) {
            changed |= mark_absent(entry);
        }
    }
    return changed;
}

/**
 *
 */
bool mad_roster_update(mad_coordinator *coordinator,
                       const mad_coordinator_world *world, mad_state *state) {
    mad_places_assign(&coordinator->places, coordinator->notes, world->peers,
                      state, world->own);
    const mad_place own_place = mad_places_own(&coordinator->places);
    bool own_is_newcomer = false;
    bool changed = update_card(state, world->own, own_place, &own_is_newcomer);
    mad_setup_add_newcomer(&coordinator->setup, own_is_newcomer);
    bool left_out = own_place == MAD_PLACE_LEFT_OUT;
    for (size_t i = 0; i < world->peers->count; ++i) {
        const mad_peer *peer = &world->peers->list[i];
        const bool is_ours =
            mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            peer->described &&
            !mad_peer_is_elsewhere(peer, world->remembered_settings_world.own);
        if (is_ours || mad_peer_is_present_with(peer, MAD_PEER_OTHER_VERSION)) {
            mad_note *note =
                mad_notes_of(coordinator->notes, world->peers, peer);
            changed |= update_card(state, &peer->message, note->place,
                                   &note->is_newcomer);
            left_out |= peer->message.sender.has_card &&
                        note->place == MAD_PLACE_LEFT_OUT;
        }
    }
    changed |= show_full(state, left_out);
    return mark_silent(coordinator, world, state) || changed;
}

/**
 *
 */
bool mad_roster_show_faults(const mad_coordinator_world *world,
                            mad_state *state) {
    const unsigned no_stream = 1U << (unsigned)MAD_FAULT_NO_STREAM;
    const mad_streams_world streams = {
        .store = world->store,
        .remembered_settings = world->remembered_settings,
        .remembered_settings_world = world->remembered_settings_world,
        .now = world->now};
    bool changed = false;
    for (size_t i = 0; i < state->card_count; ++i) {
        mad_state_card *entry = &state->cards[i];
        const uint16_t before = entry->faults;
        const bool has_fault =
            mad_streams_has_fault(world->streams, &streams, state, entry);
        entry->faults =
            (uint16_t)((before & ~no_stream) | (has_fault ? no_stream : 0U));
        changed |= entry->faults != before;
    }
    return changed;
}

/**
 * Whether a bridge's card, if it has one, has either started or failed to.
 *
 * @param state The state.
 * @param message What the bridge says.
 * @return Whether startup no longer waits for it.
 */
static bool has_settled(const mad_state *state,
                        const mad_bridge_message *message) {
    const mad_state_card *entry =
        mad_state_find_card(state, message->sender.id);
    return !message->sender.has_card ||
           (entry != nullptr && (entry->ready || entry->faults != 0));
}

/**
 *
 */
bool mad_roster_startup_is_over(const mad_coordinator *coordinator,
                                const mad_coordinator_world *world,
                                const mad_state *state) {
    bool synchronised = world->own->synchronised;
    bool settled = mad_places_own(&coordinator->places) == MAD_PLACE_LEFT_OUT ||
                   has_settled(state, world->own);
    size_t others = 0;
    for (size_t i = 0; i < world->peers->count; ++i) {
        const mad_peer *peer = &world->peers->list[i];
        const mad_place place =
            mad_notes_get(coordinator->notes, world->peers, peer).place;
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            place != MAD_PLACE_TOO_SMALL && place != MAD_PLACE_LEFT_OUT) {
            ++others;
            synchronised &= peer->message.synchronised;
            settled &= peer->described && has_settled(state, &peer->message);
        }
    }
    const bool quiet =
        mad_instant_reached(
            mad_instant_after(world->peers->last_arrival, ARRIVALS_END),
            world->now) &&
        mad_instant_reached(
            mad_instant_after(coordinator->turned_on, ARRIVALS_END),
            world->now);
    const mad_instant patience =
        mad_instant_after(coordinator->since, SYNCHRONISE_LIMIT);
    return others > 0 && settled && quiet &&
           (synchronised || mad_instant_reached(patience, world->now));
}
