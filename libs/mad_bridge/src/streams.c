#include "internal.h"
#include "mad_bridge/rates.h"

/**
 * Whether the bridge has to send its own card's stream.
 *
 * @param bridge The bridge.
 * @param state The state in effect.
 * @param own The card.
 * @return Whether the card is enabled, and a route takes its stream to a card
 * that is there.
 */
static bool has_to_send(const mad_bridge *bridge, const mad_state *state,
                        const mad_state_card *own) {
    if (!mad_card_knows_settings(&bridge->card) ||
        bridge->card.own.values.enable == 0) {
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
 * @param bridge The bridge.
 * @return The plan.
 */
static mad_audio_plan make_plan(const mad_bridge *bridge) {
    const mad_state *state = &bridge->store.current;
    const mad_state_card *own = mad_own_entry(bridge, state);
    mad_audio_plan plan = {
        .rate = state->rate,
        .is_changing = (state->host_status & MAD_HOST_RATE_CHANGING) != 0};
    if (own == nullptr || !state->on) {
        return plan;
    }
    if (has_to_send(bridge, state, own)) {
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
            .is_expected = mad_reports_is_expected(bridge, state, route)};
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
bool mad_streams_poll(mad_bridge *bridge, mad_action *action) {
    const mad_audio_plan plan = make_plan(bridge);
    if (plans_equal(&plan, &bridge->plan)) {
        return false;
    }
    bridge->plan = plan;
    action->kind = MAD_ACTION_AUDIO_PLAN;
    action->plan = plan;
    return true;
}
