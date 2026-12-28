#include "streams/streams.h"

#include "contract/host_registers.h"
#include "contract/rates.h"
#include "expected.h"

/**
 * Whether the bridge has to send its own card's stream.
 *
 * @param world What the streams depend on.
 * @param state The state in effect.
 * @param own The card.
 * @return Whether the card is enabled, and a route takes its stream to a card
 * that is there.
 */
static bool has_to_send(const mad_streams_world *world, const mad_state *state,
                        const mad_state_card *own) {
    const mad_card *card = world->remembered_settings_world.card;
    if (!mad_card_knows_settings(card) || card->own.values.enable == 0) {
        return false;
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        if (route->source.value == own->handle.value && !route->refused) {
            const mad_state_card *dest =
                mad_state_find_handle(state, route->dest);
            if (dest != nullptr && dest->present) {
                return true;
            }
        }
    }
    return false;
}

/**
 * Works out what the bridge's audio has to do.
 *
 * @param world What the streams depend on.
 * @return The plan.
 */
static mad_audio_plan make_plan(const mad_streams_world *world) {
    const mad_state *state = &world->store->current;
    const mad_state_card *own = mad_remembered_settings_own_entry(
        &world->remembered_settings_world, state);
    mad_audio_plan plan = {
        .rate = state->rate,
        .is_changing = (state->host_status & MAD_HOST_RATE_CHANGING) != 0};
    if (own == nullptr || !state->on) {
        return plan;
    }
    if (has_to_send(world, state, own)) {
        plan.sends_as = own->handle;
        plan.frame_samples =
            (uint8_t)(own->size_in_use * mad_rate_multiple(state->rate));
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        const mad_state_card *source =
            mad_state_find_handle(state, route->source);
        if (route->dest.value != own->handle.value || source == nullptr ||
            route->input == 0 || route->input > MAD_INPUTS_MAX) {
            continue;
        }
        const mad_audio_route planned = {
            .source = route->source,
            .bridge = source->bridge,
            .delay = route->delay,
            .refused = route->refused,
            .is_expected = mad_streams_is_expected(world, state, route)};
        plan.inputs[route->input - 1] = planned;
    }
    return plan;
}

/**
 * Whether two plans are the same.
 *
 * @param a The first plan.
 * @param b The second plan.
 * @return Whether they are.
 */
static bool plans_equal(const mad_audio_plan *a, const mad_audio_plan *b) {
    bool equal = a->rate == b->rate && a->is_changing == b->is_changing &&
                 a->sends_as.value == b->sends_as.value &&
                 a->frame_samples == b->frame_samples;
    for (size_t i = 0; i < MAD_INPUTS_MAX; ++i) {
        const mad_audio_route *one = &a->inputs[i];
        const mad_audio_route *other = &b->inputs[i];
        equal &= one->source.value == other->source.value &&
                 mad_same_bridge(one->bridge, other->bridge) &&
                 one->delay == other->delay && one->refused == other->refused &&
                 one->is_expected == other->is_expected;
    }
    return equal;
}

/**
 *
 */
void mad_streams_start(mad_streams *streams, mad_instant first) {
    streams->due = first;
}

/**
 *
 */
void mad_streams_forget(mad_streams *streams) {
    streams->count = 0;
    streams->is_waiting = false;
}

/**
 *
 */
void mad_streams_change_link(mad_streams *streams) {
    // By the time there is a link again, the last report is out of date.
    streams->is_waiting = false;
}

/**
 *
 */
bool mad_streams_new_plan(mad_streams *streams, const mad_streams_world *world,
                          mad_audio_plan *plan) {
    const mad_audio_plan found = make_plan(world);
    if (plans_equal(&found, &streams->plan)) {
        return false;
    }
    streams->plan = found;
    *plan = found;
    return true;
}

/**
 *
 */
bool mad_streams_report_is_due(mad_streams *streams, mad_instant now) {
    if (!mad_instant_reached(streams->due, now)) {
        return false;
    }
    while (mad_instant_reached(streams->due, now)) {
        streams->due = mad_instant_after(streams->due, MAD_REPORT_INTERVAL);
    }
    return true;
}

/**
 *
 */
mad_instant mad_streams_next_poll(const mad_streams *streams) {
    return streams->due;
}
