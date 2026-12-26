#include "base/registers.h"
#include "host_registers.h"
#include "internal.h"
#include "rules/defaults.h"
#include "rules/routes.h"

/** The largest frame size, in base samples. */
static constexpr uint16_t LARGEST_SIZE = 6;

/** The largest align group. */
static constexpr uint16_t LAST_ALIGN_GROUP = 255;

/**
 * What a command changes about one input and the stream it receives.
 */
typedef struct input_change {
    /** The input's entry, as it is to be. */
    mad_state_route route;

    /** Whether it gets another source. */
    bool has_new_source;

    /** The place of its source among the cards, or their number if it has
     * none. */
    size_t source;

    /** The frame size requested for that source, as it is to be. */
    uint16_t size_request;
} input_change;

/**
 * Gives an input the source that a command asks for.
 *
 * @param state The state.
 * @param command The command, which writes 1 to ROUTE_APPLY.
 * @param change The change to add to.
 * @return Whether that may be done.
 */
static bool change_source(const mad_state *state, const mad_command *command,
                          input_change *change) {
    const mad_handle source = {command->route_source};
    const mad_state_card *dest =
        mad_state_find_handle(state, change->route.dest);
    if (source.value != 0 && (mad_state_find_handle(state, source) == nullptr ||
                              change->route.input > dest->abilities.inputs)) {
        return false;
    }
    if (source.value != change->route.source.value) {
        change->has_new_source = true;
        change->route.source = source;
        change->route.delay_request_us = 0;
    }
    // If it was refused before, it is tried again.
    change->route.refused = false;
    return true;
}

/**
 * Works out what a command changes about the input that it selects.
 *
 * @internal
 * The registers are looked at in order of their addresses. A size that is
 * written along with a new source is therefore for that source.
 *
 * @param state The state.
 * @param command The command.
 * @param change The change to add to, which holds the input as it is.
 * @return Whether that may be done, as far as this one input goes.
 */
static bool examine_input(const mad_state *state, const mad_command *command,
                          input_change *change) {
    uint16_t apply = 0;
    mad_write_find(command, MAD_HOST_REG_ROUTE_APPLY, &apply);
    if (apply == 1 && !change_source(state, command, change)) {
        return false;
    }

    const mad_state_card *source =
        mad_state_find_handle(state, change->route.source);
    change->source =
        source != nullptr ? (size_t)(source - state->cards) : state->card_count;
    change->size_request = source != nullptr ? source->size_request : 0;
    mad_write_find(command, MAD_HOST_REG_SIZE_REQUEST, &change->size_request);
    const uint16_t size = change->size_request;
    if (size != 0 && (source == nullptr || size > LARGEST_SIZE ||
                      size < source->abilities.min_size)) {
        return false;
    }

    mad_write_find(command, MAD_HOST_REG_DELAY_REQUEST,
                   &change->route.delay_request_us);
    uint16_t align_group = change->route.align_group;
    mad_write_find(command, MAD_HOST_REG_ALIGN_GROUP, &align_group);
    change->route.align_group = (uint8_t)align_group;
    return align_group <= LAST_ALIGN_GROUP &&
           (source != nullptr || change->route.delay_request_us == 0);
}

/**
 * Whether a command changes the selected input or its stream.
 *
 * @param command The command.
 * @return Whether it does.
 */
static bool is_for_input(const mad_command *command) {
    uint16_t apply = 0;
    uint16_t value = 0;
    mad_write_find(command, MAD_HOST_REG_ROUTE_APPLY, &apply);
    return apply == 1 ||
           mad_write_find(command, MAD_HOST_REG_SIZE_REQUEST, &value) ||
           mad_write_find(command, MAD_HOST_REG_DELAY_REQUEST, &value) ||
           mad_write_find(command, MAD_HOST_REG_ALIGN_GROUP, &value);
}

/**
 * Whether two entries for the same input ask for the same.
 *
 * @param a The first entry.
 * @param b The second entry.
 * @return Whether they do.
 */
static bool is_same_route(const mad_state_route *a, const mad_state_route *b) {
    return a->source.value == b->source.value &&
           a->align_group == b->align_group &&
           a->delay_request_us == b->delay_request_us &&
           a->refused == b->refused;
}

/**
 * How far a change has got.
 */
typedef enum change_result {
    /** It is not allowed, and nothing has changed. */
    CHANGE_REFUSED,

    /** Everything is that way already. */
    CHANGE_NOT_NEEDED,

    /** It has been made. */
    CHANGE_MADE
} change_result;

/**
 * Writes what is known about an input and its stream into the state.
 *
 * @param state The state to change.
 * @param at The place of the input's entry.
 * @param change What to write.
 */
static void put_input(mad_state *state, size_t at, const input_change *change) {
    state->routes[at] = change->route;
    if (change->source < state->card_count) {
        state->cards[change->source].size_request =
            (uint8_t)change->size_request;
    }
}

/**
 * Changes an input and its stream, if every accepted route stays possible.
 *
 * @internal
 * An input without an entry has no source either, so its frame size can't be
 * all that changes.
 *
 * @param state The state to change.
 * @param capacity The smallest CAPACITY in the system.
 * @param change The change.
 * @return How it went.
 */
static change_result change_input(mad_state *state, uint8_t capacity,
                                  const input_change *change) {
    const mad_state_route *found =
        mad_state_find_route(state, change->route.dest, change->route.input);
    const uint16_t count = state->route_count;
    const size_t at =
        found != nullptr ? (size_t)(found - state->routes) : count;
    input_change before = {
        .route = {.dest = change->route.dest, .input = change->route.input},
        .source = change->source};
    if (found != nullptr) {
        before.route = *found;
    }
    if (change->source < state->card_count) {
        before.size_request = state->cards[change->source].size_request;
    }
    if (is_same_route(&before.route, &change->route) &&
        change->size_request == before.size_request) {
        return CHANGE_NOT_NEEDED;
    }
    if (found == nullptr) {
        if (count == MAD_ROUTES_MAX ||
            !mad_capacity_allows(capacity, 0, 0, (size_t)count + 1)) {
            return CHANGE_REFUSED;
        }
        ++state->route_count;
    }
    put_input(state, at, change);
    if (mad_routes_are_possible(state)) {
        mad_routes_remove_unused(state);
        return CHANGE_MADE;
    }
    put_input(state, at, &before);
    state->route_count = count;
    return CHANGE_REFUSED;
}

/**
 * Carries out what a command asks for about the input that it selects.
 *
 * @internal
 * A new route ends the default setup. That has to wait until startup is
 * complete, or the setup would never be made.
 *
 * @param state The state to change.
 * @param capacity The smallest CAPACITY in the system.
 * @param command The command.
 * @return How it went.
 */
static change_result write_input(mad_state *state, uint8_t capacity,
                                 const mad_command *command) {
    if (!is_for_input(command)) {
        return CHANGE_NOT_NEEDED;
    }
    const mad_handle dest = {command->route_dest};
    const mad_state_card *card = mad_state_find_handle(state, dest);
    if (card == nullptr || command->route_input == 0 ||
        command->route_input > MAD_MIXER_INPUTS) {
        return CHANGE_REFUSED;
    }
    const mad_state_route *found =
        mad_state_find_route(state, dest, command->route_input);
    input_change change = {
        .route = {.dest = dest, .input = (uint8_t)command->route_input}};
    if (found != nullptr) {
        change.route = *found;
    }
    if (!examine_input(state, command, &change) ||
        (change.has_new_source &&
         (state->host_status & MAD_HOST_STARTUP_COMPLETE) == 0)) {
        return CHANGE_REFUSED;
    }
    const change_result result = change_input(state, capacity, &change);
    if (result == CHANGE_MADE && change.has_new_source) {
        mad_changes_end_defaults(state);
    }
    return result;
}

/**
 *
 */
void mad_changes_end_defaults(mad_state *state) {
    state->defaults_apply = false;
    state->is_chosen = true;
}

/**
 *
 */
bool mad_changes_are_possible(const mad_bridge *bridge) {
    const mad_coordination *coordination = &bridge->coordination;
    return mad_bridge_is_coordinator(bridge) &&
           !mad_sync_is_asking(&coordination->sync) &&
           !mad_choice_is_adopting(&coordination->choice) &&
           !mad_state_version_is_none(mad_store_held(&bridge->store)->version);
}

/**
 * Whether a command changes one of a card's registers.
 *
 * @internal
 * If the card's settings are not known, any value may be a change.
 *
 * @param bridge The coordinator.
 * @param entry The card.
 * @param command The command.
 * @param address The register, which is CONTROL or INPUT_ENABLE.
 * @param mask The bits that matter.
 * @return Whether it does.
 */
static bool changes_register(const mad_bridge *bridge,
                             const mad_state_card *entry,
                             const mad_command *command, mad_register address,
                             uint16_t mask) {
    uint16_t value = 0;
    if (!mad_write_find(command, address, &value)) {
        return false;
    }
    uint16_t before = 0;
    if (!mad_queue_find(&bridge->coordination.coordinator.queue, entry->handle,
                        address, &before)) {
        const mad_card_settings *settings =
            mad_bridge_find_settings(bridge, entry->bridge, entry->card.id);
        if (settings == nullptr) {
            return true;
        }
        before = address == MAD_REG_CONTROL ? settings->enable
                                            : settings->input_enable;
    }
    return ((value ^ before) & mask) != 0;
}

/**
 *
 */
mad_result mad_changes_write_card(mad_bridge *bridge, mad_instant now,
                                  const mad_state_card *entry,
                                  const mad_command *command) {
    if (!mad_changes_are_possible(bridge) || !entry->present) {
        return MAD_RESULT_NO_ANSWER;
    }
    uint16_t control = 0;
    mad_write_find(command, MAD_REG_CONTROL, &control);
    const mad_state *held = mad_store_held(&bridge->store);
    const bool is_startup =
        (held->host_status & MAD_HOST_STARTUP_COMPLETE) == 0;
    const bool is_changed =
        changes_register(bridge, entry, command, MAD_REG_CONTROL,
                         MAD_CONTROL_ENABLE) ||
        changes_register(bridge, entry, command, MAD_REG_INPUT_ENABLE,
                         UINT16_MAX);
    if ((is_changed && is_startup) || ((control & MAD_CONTROL_ENABLE) != 0 &&
                                       !mad_card_is_compatible(entry))) {
        return MAD_RESULT_REFUSED;
    }
    if (!mad_queue_add(&bridge->coordination.coordinator.queue, command)) {
        return MAD_RESULT_NO_ANSWER;
    }
    if (is_changed && held->defaults_apply) {
        mad_changes_end_defaults(mad_store_draft(&bridge->store));
    }
    bridge->coordination.coordinator.review_due = now;
    return MAD_RESULT_SUCCESS;
}

/**
 * Carries out what a command asks for about the system's power.
 *
 * @param coordinator The coordinator's work.
 * @param state The state to change.
 * @param command The command.
 * @return Whether the state has changed.
 */
static bool write_power(mad_coordinator *coordinator, mad_state *state,
                        const mad_command *command) {
    uint16_t on = 0;
    uint16_t off = 0;
    mad_write_find(command, MAD_HOST_REG_POWER_ON, &on);
    mad_write_find(command, MAD_HOST_REG_POWER_OFF, &off);
    if (on == 1 && !state->on) {
        coordinator->power_on_due = true;
    }
    if (off != 1) {
        return false;
    }
    const bool was_on = state->on;
    coordinator->power_on_due = false;
    state->on = false;
    state->host_status =
        (uint16_t)(state->host_status & ~(unsigned)MAD_HOST_RATE_CHANGING);
    return was_on;
}

/**
 * @internal
 * NETWORK_TIME is written first, because the delay of every route depends on
 * it. It is put back if any route would no longer be possible.
 */
mad_result mad_changes_write_host(mad_bridge *bridge, mad_instant now,
                                  const mad_command *command) {
    if (!mad_changes_are_possible(bridge)) {
        return MAD_RESULT_NO_ANSWER;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    mad_store *store = &bridge->store;
    const bool had_draft = store->has_draft;
    mad_state *state = mad_store_draft(store);

    const uint16_t time_before = state->network_time_us;
    mad_write_find(command, MAD_HOST_REG_NETWORK_TIME, &state->network_time_us);
    const bool has_new_time = state->network_time_us != time_before;
    change_result result =
        has_new_time && !mad_routes_are_possible(state)
            ? CHANGE_REFUSED
            : write_input(state, mad_places_capacity(&coordinator->places),
                          command);
    bool is_changed = has_new_time || result == CHANGE_MADE;
    if (result == CHANGE_REFUSED) {
        state->network_time_us = time_before;
        is_changed = false;
    } else {
        const bool has_rate = mad_write_find(command, MAD_HOST_REG_RATE_REQUEST,
                                             &state->rate_request);
        mad_rate_ask(&coordinator->rate, has_rate);
        is_changed |= has_rate;
        is_changed |= write_power(coordinator, state, command);
    }

    if (is_changed || coordinator->power_on_due) {
        coordinator->review_due = now;
    }
    if (!is_changed && !had_draft) {
        mad_store_drop_draft(store);
    }
    return result == CHANGE_REFUSED ? MAD_RESULT_REFUSED : MAD_RESULT_SUCCESS;
}
