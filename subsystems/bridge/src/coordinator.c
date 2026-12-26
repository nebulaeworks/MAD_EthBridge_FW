#include <string.h>

#include "base/registers.h"
#include "base/time_units.h"
#include "internal.h"
#include "rules/routes.h"

/** How often the coordinator announces itself. */
static constexpr uint64_t ANNOUNCE_INTERVAL = 250 * MAD_MS;

/** How often it looks at whether the shared state has to change. Whatever
 * happens in between goes into one change. */
static constexpr uint64_t REVIEW_INTERVAL = 50 * MAD_MS;

/** How far ahead a change applies. */
static constexpr uint64_t APPLY_DELAY = 200 * MAD_MS;

/** The furthest ahead that a change may apply. */
static constexpr uint64_t APPLY_DELAY_MAX = 500 * MAD_MS;

/** How many times each change is sent. */
static constexpr uint8_t ROUNDS = 3;

/** Time between the starts of two rounds. The last one ends well before the
 * change applies, even if the state is as large as it can be. */
static constexpr uint64_t ROUND_INTERVAL = 60 * MAD_MS;

/** Time between the parts of a message. */
static constexpr uint64_t PART_INTERVAL = 1 * MAD_MS;

/** How long no new bridge may appear before startup is complete. */
static constexpr uint64_t ARRIVALS_END = 3 * MAD_SECOND;

/** The longest that startup waits for bridges to synchronise. */
static constexpr uint64_t SYNCHRONISE_LIMIT = 10 * MAD_SECOND;

/** How long a new coordinator waits to hear a bridge that the state lists,
 * before it treats that bridge's card as removed. */
static constexpr uint64_t ABSENCE_LIMIT = 3 * MAD_SECOND;

/** The sample rate of a new state, in units of 100 Hz. */
static constexpr uint16_t FIRST_RATE = 480;

/**
 * Whether a bridge that this one coordinates holds a state that would pass
 * for its own, or for a newer one. That happens if this bridge has restarted
 * and lost count.
 *
 * @param bridge The bridge.
 * @param own The version of its own state.
 * @return Whether there is one.
 */
static bool is_outranked(const mad_bridge *bridge, mad_state_version own) {
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        const mad_state_version held = peer->message.held;
        const bool same_generation = held.generation == own.generation;
        if (mad_peer_counts(peer) &&
            mad_same_bridge(peer->message.follows, bridge->config.id) &&
            (mad_state_version_newer(held, own) ||
             (same_generation && !mad_same_origin(held, own)))) {
            return true;
        }
    }
    return false;
}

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
    const bool identified = message->card.contract != 0;
    if (entry == nullptr) {
        if (place != MAD_PLACE_IN && place != MAD_PLACE_TOO_SMALL) {
            return false;
        }
        entry = add_entry(state, message->sender.id);
        if (entry == nullptr) {
            return false;
        }
    }

    mad_state_card updated = *entry;
    if (identified) {
        if (entry->card.contract == 0 || entry->card.id != message->card.id) {
            // If there was a card before, a different one has taken its place.
            mad_routes_drop_card(state, entry->handle);
            updated.size_request = 0;
            updated.size_in_use = 0;
            *is_newcomer = true;
        }
        updated.card = message->card;
    }
    updated.abilities = message->abilities;
    // This one is not up to the card's bridge, see show_stream_faults().
    const unsigned no_stream = 1U << (unsigned)MAD_FAULT_NO_STREAM;
    updated.faults = (uint16_t)((message->faults & ~no_stream) |
                                (updated.faults & no_stream));
    if (place == MAD_PLACE_TOO_SMALL) {
        updated.faults |= (uint16_t)(1U << (unsigned)MAD_FAULT_VERSION);
    }
    updated.restarts = message->restarts;
    updated.present = true;
    updated.ready = (message->status & MAD_STATUS_READY) != 0;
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
 * Brings the whole card list up to date.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state to change.
 * @return Whether anything changed.
 */
static bool update_cards(mad_bridge *bridge, mad_instant now,
                         mad_state *state) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    const mad_bridge_message own = mad_bridge_describe(bridge);
    mad_places_assign(&coordinator->places, &bridge->peers, state, &own);
    const mad_place own_place = mad_places_own(&coordinator->places);
    bool own_is_newcomer = false;
    bool changed = update_card(state, &own, own_place, &own_is_newcomer);
    mad_setup_add_newcomer(&coordinator->setup, own_is_newcomer);
    bool left_out = own_place == MAD_PLACE_LEFT_OUT;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        const bool is_ours = mad_peer_counts(peer) && peer->described &&
                             !mad_peer_is_elsewhere(peer, bridge->config.id);
        if (is_ours || mad_peer_is_foreign(peer)) {
            changed |= update_card(state, &peer->message, peer->place,
                                   &peer->is_newcomer);
            left_out |= peer->message.sender.has_card &&
                        peer->place == MAD_PLACE_LEFT_OUT;
        }
    }
    changed |= show_full(state, left_out);

    if (!mad_instant_reached(
            mad_instant_after(coordinator->since, ABSENCE_LIMIT), now)) {
        return changed;
    }
    for (size_t i = 0; i < state->card_count; ++i) {
        mad_state_card *entry = &state->cards[i];
        const mad_peer *peer = mad_peers_get(&bridge->peers, entry->bridge);
        if (!mad_same_bridge(entry->bridge, bridge->config.id) &&
            (peer == nullptr || !peer->present)) {
            changed |= mark_absent(entry);
        }
    }
    return changed;
}

/**
 * Shows which cards have an input that does not receive its stream.
 *
 * @param bridge The coordinator.
 * @param state The state to change, whose card list is up to date.
 * @return Whether anything changed.
 */
static bool show_stream_faults(mad_bridge *bridge, mad_state *state) {
    const unsigned no_stream = 1U << (unsigned)MAD_FAULT_NO_STREAM;
    bool changed = false;
    for (size_t i = 0; i < state->card_count; ++i) {
        mad_state_card *entry = &state->cards[i];
        const uint16_t before = entry->faults;
        const bool has_fault = mad_reports_has_fault(bridge, state, entry);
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
 * Whether startup can be declared complete. It does not wait for bridges or
 * cards that there is no room for.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state, with its card list up to date.
 * @return Whether it can.
 */
static bool startup_is_over(const mad_bridge *bridge, mad_instant now,
                            const mad_state *state) {
    const mad_coordination *coordination = &bridge->coordination;
    const mad_bridge_message own = mad_bridge_describe(bridge);
    bool synchronised = own.synchronised;
    bool settled = mad_places_own(&coordination->coordinator.places) ==
                       MAD_PLACE_LEFT_OUT ||
                   has_settled(state, &own);
    size_t others = 0;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_counts(peer) && peer->place != MAD_PLACE_TOO_SMALL &&
            peer->place != MAD_PLACE_LEFT_OUT) {
            ++others;
            synchronised &= peer->message.synchronised;
            settled &= peer->described && has_settled(state, &peer->message);
        }
    }
    const mad_instant quiet =
        mad_instant_after(coordination->last_arrival, ARRIVALS_END);
    const mad_instant patience =
        mad_instant_after(coordination->coordinator.since, SYNCHRONISE_LIMIT);
    return others > 0 && settled && mad_instant_reached(quiet, now) &&
           (synchronised || mad_instant_reached(patience, now));
}

/**
 * Gives the draft a version and a time, and begins to send it.
 *
 * @internal
 * No change may apply before the one it follows, which matters if a new
 * coordinator takes over one that is still waiting. That limit is dropped
 * if the time of the waiting one is out of range, because it was then set
 * by a clock that does not agree with this one.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The draft, from mad_store_draft().
 */
static void publish(mad_bridge *bridge, mad_instant now, mad_state *state) {
    mad_coordination *coordination = &bridge->coordination;
    mad_coordinator *coordinator = &coordination->coordinator;
    mad_store *store = &bridge->store;

    if (coordinator->new_generation) {
        coordination->highest_generation =
            mad_generation_after(coordination->highest_generation);
        state->version.generation = coordination->highest_generation;
        state->version.change = 1;
        state->version.coordinator = bridge->config.id;
        state->version.session = coordination->session;
        coordinator->new_generation = false;
    } else {
        ++state->version.change;
    }

    const uint64_t shared = mad_clock_shared(&bridge->clock, now).ns;
    const uint64_t waiting = state->apply_at.ns - shared;
    state->apply_at.ns = shared + APPLY_DELAY;
    if (store->next_waiting && waiting > APPLY_DELAY &&
        waiting <= APPLY_DELAY_MAX) {
        state->apply_at.ns = shared + waiting;
    }
    mad_store_commit(store);

    coordinator->rounds = bridge->link_up ? ROUNDS : 0;
    coordinator->part = 0;
    coordinator->part_due = now;
    coordinator->round_began = now;
}

/**
 * Forgets which cards are new, because that was about another state.
 *
 * @param bridge The coordinator.
 */
static void forget_newcomers(mad_bridge *bridge) {
    mad_setup_forget_newcomer(&bridge->coordination.coordinator.setup);
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        bridge->peers.list[i].is_newcomer = false;
    }
}

/**
 *
 */
void mad_coordinator_begin(mad_bridge *bridge, mad_instant now) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_begin_as_coordinator(&sync);
    mad_commands_cancel(&bridge->commands, MAD_USER_SETUP);
    mad_follower_coordinate(&bridge->coordination.follower, bridge->config.id);
    mad_store_drop_draft(&bridge->store);
    mad_memory_begin_to_follow(&bridge->memory, &bridge->peers);

    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    memset(coordinator, 0, sizeof *coordinator);
    forget_newcomers(bridge);
    coordinator->since = now;
    mad_choice_begin_coordinating(&bridge->coordination.choice);
    coordinator->new_generation = true;
    coordinator->review_due = now;
    mad_coordinator_change_link(bridge, now);
}

/**
 *
 */
void mad_coordinator_stop(mad_bridge *bridge) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_cancel(&sync);
    mad_commands_cancel(&bridge->commands, MAD_USER_SETUP);
    mad_store_drop_draft(&bridge->store);
    mad_follower_stop(&bridge->coordination.follower);
    bridge->coordination.coordinator.rounds = 0;
    mad_queue_clear(&bridge->coordination.coordinator.queue);
    mad_setup_forget_queued(&bridge->coordination.coordinator.setup);
}

/**
 *
 */
void mad_coordinator_change_link(mad_bridge *bridge, mad_instant now) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    // What it announced before says nothing about who follows it now.
    coordinator->has_announced = false;
    if (bridge->link_up) {
        coordinator->announce_due = mad_bridge_soon(bridge, now);
    } else {
        coordinator->announce_due.ns = MAD_NEVER;
        coordinator->rounds = 0;
    }
}

/**
 *
 */
mad_coordinator_message mad_coordinator_describe(const mad_bridge *bridge) {
    mad_coordinator_message message = {};
    message.sender = mad_bridge_describe(bridge).sender;
    message.held = mad_store_held(&bridge->store)->version;
    message.followers = 1;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_counts(peer) &&
            mad_same_bridge(peer->message.follows, bridge->config.id)) {
            ++message.followers;
        }
    }
    return message;
}

/**
 * @internal
 * A peer that does not send its state is passed over until its next BRIDGE
 * message, by forgetting what it holds.
 */
void mad_coordinator_adopted(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id target, bool received) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    coordinator->review_due = now;
    if (received) {
        // Bridges that only this state lists may not have been heard yet.
        coordinator->since = now;
        coordinator->new_generation = true;
        forget_newcomers(bridge);
        return;
    }
    mad_peer *peer = mad_peers_find(&bridge->peers, target);
    if (peer != nullptr) {
        memset(&peer->message.held, 0, sizeof peer->message.held);
    }
}

/**
 * Turns the system on, with nothing left of the setup from before.
 *
 * @internal
 * Until the bridges say otherwise, their last messages are about the time
 * before this. Startup therefore begins as if all of them had just arrived.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state, which is off.
 */
static void turn_on(mad_bridge *bridge, mad_instant now, mad_state *state) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    coordinator->power_on_due = false;
    mad_queue_clear(&coordinator->queue);
    mad_setup_forget_queued(&coordinator->setup);
    mad_rate_reset(&coordinator->rate);
    coordinator->since = now;
    bridge->coordination.last_arrival = now;
    mad_commands_cancel(&bridge->commands, MAD_USER_SETUP);
    forget_newcomers(bridge);

    state->card_count = 0;
    state->route_count = 0;
    state->host_status = 0;
    state->rate = FIRST_RATE;
    state->rate_request = 0;
    state->network_time_us = 0;
    state->on = true;
    state->defaults_apply = true;
    state->is_new = false;
    state->is_chosen = true;
}

/**
 * Starts the system from nothing, if there is no state or it has to be turned
 * on.
 *
 * @internal
 * Every bridge has to apply the state that is off before the one that is on.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The draft.
 * @return Whether it has.
 */
static bool begin_system(mad_bridge *bridge, mad_instant now,
                         mad_state *state) {
    const mad_store *store = &bridge->store;
    if (mad_state_version_is_none(mad_store_held(store)->version)) {
        state->rate = FIRST_RATE;
        state->on = true;
        state->defaults_apply = true;
        state->is_new = true;
        return true;
    }
    if (bridge->coordination.coordinator.power_on_due && !store->current.on) {
        turn_on(bridge, now, state);
        return true;
    }
    return false;
}

/**
 * Asks the peer whose state this coordinator has to fetch, if there is one.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @return Whether it asked.
 */
static bool ask_for_better_state(mad_bridge *bridge, mad_instant now) {
    const mad_peer *holder = mad_choice_find_state(
        &bridge->coordination.choice, &bridge->store, &bridge->peers,
        bridge->config.id, bridge->link_up);
    if (holder == nullptr) {
        return false;
    }
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_ask(&sync, now, holder->id);
    return true;
}

/**
 * Picks the sample rate, and notes whether a change of rate is over.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state, with its cards and routes up to date.
 * @param is_startup Whether startup has just been completed.
 * @return Whether the state changed.
 */
static bool review_rate(mad_bridge *bridge, mad_instant now, mad_state *state,
                        bool is_startup) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_rate_world world = {
        .peers = &bridge->peers,
        .memory = &bridge->memory,
        .memory_world = mad_bridge_memory_world(bridge),
        .queue = &coordinator->queue,
        .own = &own,
        .own_is_newcomer = mad_setup_own_is_newcomer(&coordinator->setup),
        .now = now,
        .next_waiting = bridge->store.next_waiting};
    return mad_rate_review(&coordinator->rate, &world, state, is_startup);
}

/**
 *
 */
void mad_coordinator_poll(mad_bridge *bridge, mad_instant now) {
    mad_coordination *coordination = &bridge->coordination;
    mad_coordinator *coordinator = &coordination->coordinator;
    mad_store *store = &bridge->store;
    if (!mad_bridge_is_coordinator(bridge) ||
        mad_sync_is_asking(&coordination->sync) ||
        !mad_instant_reached(coordinator->review_due, now)) {
        return;
    }
    coordinator->review_due = mad_instant_after(now, REVIEW_INTERVAL);

    if (ask_for_better_state(bridge, now)) {
        return;
    }
    mad_choice_stop_adopting(&coordination->choice);

    const mad_state_version held = mad_store_held(store)->version;
    if (mad_state_version_is_none(held) || is_outranked(bridge, held)) {
        coordinator->new_generation = true;
    }
    if (store->next_waiting && !coordinator->new_generation) {
        return;
    }

    // If there is a draft already, a controller has changed something.
    bool changed = store->has_draft || coordinator->new_generation;
    mad_state *state = mad_store_draft(store);
    changed |= begin_system(bridge, now, state);
    changed |= update_cards(bridge, now, state);
    changed |= show_stream_faults(bridge, state);
    const bool is_startup =
        state->on && (state->host_status & MAD_HOST_STARTUP_COMPLETE) == 0 &&
        startup_is_over(bridge, now, state);
    if (is_startup) {
        state->host_status |= MAD_HOST_STARTUP_COMPLETE;
        state->is_new = false;
        changed = true;
    }
    if (changed) {
        mad_bridge_add_routes(bridge, state);
    }
    changed |= review_rate(bridge, now, state, is_startup);
    if (changed) {
        mad_routes_plan(state);
        publish(bridge, now, state);
    } else {
        mad_store_drop_draft(store);
    }
    mad_bridge_write_cards(bridge, now);
}

/**
 *
 */
bool mad_coordinator_send(mad_bridge *bridge, mad_instant now,
                          mad_action *action) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return false;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;

    if (mad_instant_reached(coordinator->announce_due, now)) {
        while (mad_instant_reached(coordinator->announce_due, now)) {
            coordinator->announce_due =
                mad_instant_after(coordinator->announce_due, ANNOUNCE_INTERVAL);
        }
        coordinator->announced = mad_coordinator_describe(bridge);
        coordinator->has_announced = true;
        action->kind = MAD_ACTION_SEND_FRAME;
        action->frame_size =
            mad_write_coordinator_frame(&coordinator->announced, action->frame);
        return true;
    }

    if (coordinator->rounds == 0 ||
        !mad_instant_reached(coordinator->part_due, now)) {
        return false;
    }
    const mad_state *state = mad_store_held(&bridge->store);
    const mad_state_envelope envelope = {.from = bridge->config.id};
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size = mad_write_state_frame(
        state, nullptr, coordinator->part, &envelope, action->frame);
    coordinator->part_due = mad_instant_after(now, PART_INTERVAL);
    if (++coordinator->part == mad_state_part_count(state, nullptr)) {
        --coordinator->rounds;
        coordinator->part = 0;
        coordinator->round_began =
            mad_instant_after(coordinator->round_began, ROUND_INTERVAL);
        coordinator->part_due = coordinator->round_began;
    }
    return true;
}

/**
 *
 */
mad_instant mad_coordinator_next_poll(const mad_bridge *bridge) {
    mad_instant next = {MAD_NEVER};
    if (!mad_bridge_is_coordinator(bridge)) {
        return next;
    }
    const mad_coordinator *coordinator = &bridge->coordination.coordinator;
    next = coordinator->announce_due;
    if (!mad_sync_is_asking(&bridge->coordination.sync)) {
        next = mad_instant_earlier(next, coordinator->review_due);
    }
    if (coordinator->rounds > 0) {
        next = mad_instant_earlier(next, coordinator->part_due);
    }
    return next;
}
