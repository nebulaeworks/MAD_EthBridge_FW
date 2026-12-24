#include <string.h>

#include "internal.h"
#include "mad_bridge/registers.h"
#include "time_units.h"

/** How often the coordinator announces itself. */
#define ANNOUNCE_INTERVAL (250 * MAD_MS)

/** How often it looks at whether the shared state has to change. Whatever
 * happens in between goes into one change. */
#define REVIEW_INTERVAL (50 * MAD_MS)

/** How far ahead a change applies. */
#define APPLY_DELAY (200 * MAD_MS)

/** The furthest ahead that a change may apply. */
#define APPLY_DELAY_MAX (500 * MAD_MS)

/** How many times each change is sent. */
#define ROUNDS 3

/** Time between the starts of two rounds. The last one ends well before the
 * change applies, even if the state is as large as it can be. */
#define ROUND_INTERVAL (60 * MAD_MS)

/** Time between the parts of a message. */
#define PART_INTERVAL (1 * MAD_MS)

/** How long no new bridge may appear before startup is complete. */
#define ARRIVALS_END (3 * MAD_SECOND)

/** The longest that startup waits for bridges to synchronise. */
#define SYNCHRONISE_LIMIT (10 * MAD_SECOND)

/** How long a new coordinator waits to hear a bridge that the state lists,
 * before it treats that bridge's card as removed. */
#define ABSENCE_LIMIT (3 * MAD_SECOND)

/** The sample rate of a new state, in units of 100 Hz. */
#define FIRST_RATE 480

/**
 * Whether one state is to be taken over rather than another: an
 * established one before a new one, then the newer version.
 *
 * @param a The version of the first state.
 * @param a_is_new Whether the first state is new.
 * @param b The version of the second state.
 * @param b_is_new Whether the second state is new.
 * @return Whether the first one is better.
 */
static bool is_better(mad_state_version a, bool a_is_new, mad_state_version b,
                      bool b_is_new) {
    if (mad_state_version_is_none(a) || mad_state_version_is_none(b)) {
        return !mad_state_version_is_none(a);
    }
    return a_is_new != b_is_new ? !a_is_new : mad_state_version_newer(a, b);
}

/**
 * The peer that holds the best state to take over.
 *
 * @param bridge The bridge.
 * @return The peer, or NULL if none holds a state.
 */
static const mad_peer *best_holder(const mad_bridge *bridge) {
    const mad_peer *best = NULL;
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        if (!mad_peer_counts(peer) ||
            mad_state_version_is_none(peer->message.held)) {
            continue;
        }
        if (best == NULL ||
            is_better(peer->message.held, peer->message.sender.state_is_new,
                      best->message.held, best->message.sender.state_is_new)) {
            best = peer;
        }
    }
    return best;
}

/**
 * Whether a bridge that this one coordinates holds a state that would pass
 * for a newer one than its own. That happens if this bridge has restarted
 * and lost count.
 *
 * @param bridge The bridge.
 * @param own The version of its own state.
 * @return Whether there is one.
 */
static bool is_outranked(const mad_bridge *bridge, mad_state_version own) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        const mad_state_version held = peer->message.held;
        const bool same_generation = held.generation == own.generation;
        if (mad_peer_counts(peer) &&
            mad_same_bridge(peer->message.follows, bridge->config.id) &&
            (mad_state_version_newer(held, own) ||
             (same_generation &&
              !mad_same_bridge(held.coordinator, own.coordinator)))) {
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
 * @return The entry, or NULL if there is none.
 */
static mad_state_card *find_entry(mad_state *state, mad_bridge_id bridge) {
    for (size_t i = 0; i < state->card_count; ++i) {
        if (mad_same_bridge(state->cards[i].bridge, bridge)) {
            return &state->cards[i];
        }
    }
    return NULL;
}

/**
 * Picks a handle that no card has.
 *
 * @param state The state.
 * @return The handle.
 */
static mad_handle free_handle(const mad_state *state) {
    mad_handle handle = {1};
    for (size_t i = 0; i < state->card_count; ++i) {
        if (state->cards[i].handle.value >= handle.value) {
            handle.value = (uint16_t)(state->cards[i].handle.value + 1);
        }
    }
    if (handle.value == MAD_HOST_HANDLE) {
        ++handle.value;
    }
    return handle;
}

/**
 * Adds an entry for a card, in order of bridge ID.
 *
 * @param state The state.
 * @param bridge The card's bridge.
 * @return The entry, or NULL if there is no room.
 */
static mad_state_card *add_entry(mad_state *state, mad_bridge_id bridge) {
    if (state->card_count == MAD_CARDS_MAX) {
        return NULL;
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
 * Forgets the routes to and from a card.
 *
 * @param state The state.
 * @param handle The card's handle.
 */
static void drop_routes(mad_state *state, mad_handle handle) {
    uint16_t kept = 0;
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route route = state->routes[i];
        if (route.dest.value != handle.value &&
            route.source.value != handle.value) {
            state->routes[kept++] = route;
        }
    }
    state->route_count = kept;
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
 * @return Whether anything changed.
 */
static bool update_card(mad_state *state, const mad_bridge_message *message) {
    mad_state_card *entry = find_entry(state, message->sender.id);
    if (!message->sender.has_card) {
        return entry != NULL && mark_absent(entry);
    }
    const bool identified = message->card.contract != 0;
    if (entry == NULL) {
        if (!identified && message->faults == 0) {
            return false;
        }
        entry = add_entry(state, message->sender.id);
        if (entry == NULL) {
            return false;
        }
    }

    mad_state_card updated = *entry;
    if (identified) {
        if (entry->card.contract != 0 && entry->card.id != message->card.id) {
            // A different card has taken this one's place.
            drop_routes(state, entry->handle);
            updated.size_request = 0;
            updated.size_in_use = 0;
        }
        updated.card = message->card;
    }
    updated.abilities = message->abilities;
    updated.faults = message->faults;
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
 * Brings the whole card list up to date.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param state The state to change.
 * @return Whether anything changed.
 */
static bool update_cards(const mad_bridge *bridge, mad_instant now,
                         mad_state *state) {
    const mad_bridge_message own = mad_bridge_describe(bridge);
    bool changed = update_card(state, &own);
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        if (mad_peer_counts(peer) && peer->described) {
            changed |= update_card(state, &peer->message);
        }
    }

    if (!mad_instant_reached(
            mad_instant_after(bridge->coordination.coordinator.since,
                              ABSENCE_LIMIT),
            now)) {
        return changed;
    }
    for (size_t i = 0; i < state->card_count; ++i) {
        mad_state_card *entry = &state->cards[i];
        const mad_peer *peer = mad_bridge_find_peer(bridge, entry->bridge);
        if (!mad_same_bridge(entry->bridge, bridge->config.id) &&
            (peer == NULL || !peer->present)) {
            changed |= mark_absent(entry);
        }
    }
    return changed;
}

/**
 * Whether a bridge's card, if it has one, is listed and has either started
 * or failed to.
 *
 * @param state The state.
 * @param message What the bridge says.
 * @return Whether startup no longer waits for it.
 */
static bool has_settled(const mad_state *state,
                        const mad_bridge_message *message) {
    if (!message->sender.has_card) {
        return true;
    }
    const mad_state_card *entry =
        mad_state_find_card(state, message->sender.id);
    return entry != NULL && (entry->ready || entry->faults != 0);
}

/**
 * Whether startup can be declared complete.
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
    bool settled = has_settled(state, &own);
    size_t others = 0;
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        if (mad_peer_counts(peer)) {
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
        state->version.generation = ++coordination->highest_generation;
        state->version.change = 1;
        state->version.coordinator = bridge->config.id;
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
 *
 */
void mad_coordinator_begin(mad_bridge *bridge, mad_instant now) {
    mad_exchange_cancel(bridge);
    bridge->coordination.follows = bridge->config.id;

    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    memset(coordinator, 0, sizeof *coordinator);
    coordinator->since = now;
    coordinator->adopting = true;
    coordinator->new_generation = true;
    coordinator->review_due = now;
    mad_coordinator_change_link(bridge, now);
}

/**
 *
 */
void mad_coordinator_stop(mad_bridge *bridge) {
    const mad_bridge_id none = {{0}};
    mad_exchange_cancel(bridge);
    bridge->coordination.follows = none;
    bridge->coordination.coordinator.rounds = 0;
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
    mad_coordinator_message message = {0};
    message.sender = mad_bridge_describe(bridge).sender;
    message.held = mad_store_held(&bridge->store)->version;
    message.followers = 1;
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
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
        coordinator->adopting = false;
        coordinator->new_generation = true;
        return;
    }
    mad_peer *peer = mad_peers_find(bridge, target);
    if (peer != NULL) {
        memset(&peer->message.held, 0, sizeof peer->message.held);
    }
}

/**
 *
 */
void mad_coordinator_poll(mad_bridge *bridge, mad_instant now) {
    mad_coordination *coordination = &bridge->coordination;
    mad_coordinator *coordinator = &coordination->coordinator;
    mad_store *store = &bridge->store;
    if (!mad_bridge_is_coordinator(bridge) || coordination->request.active ||
        !mad_instant_reached(coordinator->review_due, now)) {
        return;
    }
    coordinator->review_due = mad_instant_after(now, REVIEW_INTERVAL);

    const mad_state *held = mad_store_held(store);
    const mad_peer *best = bridge->link_up ? best_holder(bridge) : NULL;
    const bool must_replace_new = !mad_store_is_established(store) &&
                                  best != NULL &&
                                  !best->message.sender.state_is_new;
    if (best != NULL &&
        (must_replace_new ||
         (coordinator->adopting &&
          is_better(best->message.held, best->message.sender.state_is_new,
                    held->version, held->is_new)))) {
        coordinator->adopting = true;
        mad_exchange_ask(bridge, now, best->id);
        return;
    }
    coordinator->adopting = false;

    const bool has_none = mad_state_version_is_none(held->version);
    if (has_none || is_outranked(bridge, held->version)) {
        coordinator->new_generation = true;
    }
    if (store->next_waiting && !coordinator->new_generation) {
        return;
    }

    mad_state *state = mad_store_draft(store);
    if (has_none) {
        state->rate = FIRST_RATE;
        state->on = true;
        state->defaults_apply = true;
        state->is_new = true;
    }
    bool changed = update_cards(bridge, now, state);
    if ((state->host_status & MAD_HOST_STARTUP_COMPLETE) == 0 &&
        startup_is_over(bridge, now, state)) {
        state->host_status |= MAD_HOST_STARTUP_COMPLETE;
        state->is_new = false;
        changed = true;
    }
    if (changed || coordinator->new_generation) {
        publish(bridge, now, state);
    }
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
    action->frame_size = mad_write_state_frame(state, coordinator->part,
                                               &envelope, action->frame);
    coordinator->part_due = mad_instant_after(now, PART_INTERVAL);
    if (++coordinator->part == mad_state_part_count(state)) {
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
    if (!bridge->coordination.request.active) {
        next = mad_instant_earlier(next, coordinator->review_due);
    }
    if (coordinator->rounds > 0) {
        next = mad_instant_earlier(next, coordinator->part_due);
    }
    return next;
}
