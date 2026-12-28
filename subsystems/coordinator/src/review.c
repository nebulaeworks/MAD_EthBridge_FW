#include "base/time_units.h"
#include "contract/registers.h"
#include "parts.h"
#include "rules/routes.h"

/** How often it looks at whether the shared state has to change. Whatever
 * happens in between goes into one change. */
static constexpr uint64_t REVIEW_INTERVAL = 50 * MAD_MS;

/** How far ahead a change applies. */
static constexpr uint64_t APPLY_DELAY = 200 * MAD_MS;

/** The furthest ahead that a change may apply. */
static constexpr uint64_t APPLY_DELAY_MAX = 500 * MAD_MS;

/** The sample rate of a new state, in units of 100 Hz. */
static constexpr uint16_t FIRST_RATE = 480;

/**
 * Whether two states were made by the same coordinator, without a restart in
 * between.
 *
 * @param a The version of the first state.
 * @param b The version of the second state.
 * @return Whether they were.
 */
static bool is_same_origin(mad_state_version a, mad_state_version b) {
    return mad_same_bridge(a.coordinator, b.coordinator) &&
           a.session == b.session;
}

/**
 * Whether a bridge that this one coordinates holds a state that would pass
 * for its own, or for a newer one. That happens if this bridge has restarted
 * and lost count.
 *
 * @param world What the coordinator depends on.
 * @param own The version of its own state.
 * @return Whether there is one.
 */
static bool is_outranked(const mad_coordinator_world *world,
                         mad_state_version own) {
    for (size_t i = 0; i < world->peers->count; ++i) {
        const mad_peer *peer = &world->peers->list[i];
        const mad_state_version held = peer->message.held;
        const bool same_generation = held.generation == own.generation;
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            mad_same_bridge(peer->message.follows,
                            world->remembered_settings_world.own) &&
            (mad_state_version_newer(held, own) ||
             (same_generation && !is_same_origin(held, own)))) {
            return true;
        }
    }
    return false;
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
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param state The draft, from mad_store_draft().
 */
static void publish(mad_coordinator *coordinator,
                    const mad_coordinator_world *world, mad_state *state) {
    if (coordinator->new_generation) {
        const uint32_t heard = world->peers->highest_generation;
        coordinator->last_generation = mad_generation_after(
            mad_generation_higher(heard, coordinator->last_generation)
                ? heard
                : coordinator->last_generation);
        state->version.generation = coordinator->last_generation;
        state->version.change = 1;
        state->version.coordinator = world->remembered_settings_world.own;
        state->version.session = coordinator->session;
        coordinator->new_generation = false;
    } else {
        ++state->version.change;
    }

    const uint64_t shared = mad_clock_shared(world->clock, world->now).ns;
    const uint64_t waiting = state->apply_at.ns - shared;
    state->apply_at.ns = shared + APPLY_DELAY;
    if (world->store->next_waiting && waiting > APPLY_DELAY &&
        waiting <= APPLY_DELAY_MAX) {
        state->apply_at.ns = shared + waiting;
    }
    mad_store_commit(world->store);
    mad_broadcast_begin(&coordinator->broadcast, world->now, world->link_up);
}

/**
 * Turns the system on, with nothing left of the setup from before.
 *
 * @internal
 * Until the bridges say otherwise, their last messages are about the time
 * before this. Startup therefore begins as if all of them had just arrived.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param state The state, which is off.
 */
static void turn_on(mad_coordinator *coordinator,
                    const mad_coordinator_world *world, mad_state *state) {
    coordinator->power_on_due = false;
    mad_queue_clear(&coordinator->queue);
    mad_setup_forget_queued(&coordinator->setup);
    mad_rate_reset(&coordinator->rate);
    coordinator->since = world->now;
    coordinator->turned_on = world->now;
    mad_requests_cancel(world->requests, MAD_USER_SETUP);
    mad_coordinator_forget_newcomers(coordinator, world);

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
 * @param coordinator The coordinator's work.
 * @param world What it depends on.
 * @param state The draft.
 * @return Whether it has.
 */
static bool begin_system(mad_coordinator *coordinator,
                         const mad_coordinator_world *world, mad_state *state) {
    const mad_store *store = world->store;
    if (mad_state_version_is_none(mad_store_held(store)->version)) {
        state->rate = FIRST_RATE;
        state->on = true;
        state->defaults_apply = true;
        state->is_new = true;
        return true;
    }
    if (coordinator->power_on_due && !store->current.on) {
        turn_on(coordinator, world, state);
        return true;
    }
    return false;
}

/**
 * Declares startup complete, if it is over.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @param state The draft, with its card list up to date.
 * @return Whether it has.
 */
static bool finish_startup(const mad_coordinator *coordinator,
                           const mad_coordinator_world *world,
                           mad_state *state) {
    const bool is_over =
        state->on && (state->host_status & MAD_HOST_STARTUP_COMPLETE) == 0 &&
        mad_roster_startup_is_over(coordinator, world, state);
    if (is_over) {
        state->host_status |= MAD_HOST_STARTUP_COMPLETE;
        state->is_new = false;
    }
    return is_over;
}

/**
 * Brings the draft up to date, as far as the cards and the setup go, and picks
 * the sample rate.
 *
 * @param coordinator The coordinator's work.
 * @param world What it depends on, with what the bridge says about its own
 * card.
 * @param state The draft.
 * @param changed Whether it has changed already.
 * @return Whether it has changed.
 */
static bool update_draft(mad_coordinator *coordinator,
                         const mad_coordinator_world *world, mad_state *state,
                         bool changed) {
    changed |= begin_system(coordinator, world, state);
    changed |= mad_roster_update(coordinator, world, state);
    changed |= mad_roster_show_faults(world, state);
    const bool is_startup = finish_startup(coordinator, world, state);
    changed |= is_startup;
    if (changed) {
        const mad_setup_world setup =
            mad_coordinator_setup_world(coordinator, world);
        mad_setup_add_routes(&coordinator->setup, &setup, state);
    }
    const mad_rate_world rate = mad_coordinator_rate_world(coordinator, world);
    return mad_rate_review(&coordinator->rate, &rate, state, is_startup) ||
           changed;
}

/**
 *
 */
bool mad_coordinator_begin_review(mad_coordinator *coordinator,
                                  mad_instant now) {
    if (!mad_instant_reached(coordinator->review_due, now)) {
        return false;
    }
    coordinator->review_due = mad_instant_after(now, REVIEW_INTERVAL);
    return true;
}

/**
 *
 */
void mad_coordinator_review(mad_coordinator *coordinator,
                            const mad_coordinator_world *world) {
    mad_store *store = world->store;
    const mad_state_version held = mad_store_held(store)->version;
    if (mad_state_version_is_none(held) || is_outranked(world, held)) {
        coordinator->new_generation = true;
    }
    if (store->next_waiting && !coordinator->new_generation) {
        return;
    }

    // If there is a draft already, a controller has changed something.
    const bool had_change = store->has_draft || coordinator->new_generation;
    mad_state *state = mad_store_draft(store);
    if (update_draft(coordinator, world, state, had_change)) {
        mad_routes_plan(state);
        publish(coordinator, world, state);
    } else {
        mad_store_drop_draft(store);
    }
    const mad_setup_world setup =
        mad_coordinator_setup_world(coordinator, world);
    mad_setup_write_cards(&coordinator->setup, &setup);
}
