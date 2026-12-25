#include "mad_bridge/routes.h"

#include <stddef.h>

#include "mad_bridge/rates.h"
#include "mad_bridge/registers.h"

/** The largest frame size, in base samples. */
static constexpr uint8_t LARGEST_SIZE = 6;

/** Sample rates are in units of 100 Hz, so this many microseconds at a rate of
 * 1 make one sample. */
static constexpr uint64_t SAMPLE_US = 10'000;

/**
 * Looks up a card by its handle.
 *
 * @param state The state.
 * @param handle The handle.
 * @return Its place among the cards, or their number if there is none.
 */
static size_t find_card(const mad_state *state, mad_handle handle) {
    size_t at = 0;
    while (at < state->card_count &&
           state->cards[at].handle.value != handle.value) {
        ++at;
    }
    return at;
}

/**
 * The smallest frame size that is safe for a card's bridge.
 *
 * @param card The card.
 * @return The size, from 1 to 6 whatever the bridge has declared.
 */
static uint8_t safe_size(const mad_state_card *card) {
    const uint8_t size = card->abilities.safe_size;
    if (size == 0) {
        return 1;
    }
    return size > LARGEST_SIZE ? LARGEST_SIZE : size;
}

/**
 * Works out the frame size of every stream, from the routes that are accepted.
 *
 * @param state The state to change.
 */
static void set_sizes(mad_state *state) {
    for (size_t i = 0; i < state->card_count; ++i) {
        state->cards[i].size_in_use = 0;
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        const size_t from = find_card(state, route->source);
        const size_t to = find_card(state, route->dest);
        if (route->refused || from == state->card_count ||
            to == state->card_count) {
            continue;
        }
        mad_state_card *source = &state->cards[from];
        uint8_t size = source->size_request;
        if (size == 0) {
            const uint8_t sends = safe_size(source);
            const uint8_t receives = safe_size(&state->cards[to]);
            size = sends > receives ? sends : receives;
        }
        if (size > source->size_in_use) {
            source->size_in_use = size;
        }
    }
}

/**
 * How long the network may hold up a frame: 10 us for the switch and clock
 * error, and the time for one control frame and 15 audio frames of the largest
 * size to pass through one port.
 *
 * @param state The state.
 * @return The time, in microseconds.
 */
static uint32_t network_time(const mad_state *state) {
    if (state->network_time_us != 0) {
        return state->network_time_us;
    }
    switch (mad_rate_multiple(state->rate)) {
    case 2:
        return 33;
    case 4:
        return 44;
    case 8:
        return 67;
    default:
        return 27;
    }
}

/**
 * The delay that one route needs, or that a user has asked for, whatever its
 * align group.
 *
 * @param state The state, with its frame sizes worked out.
 * @param route The route, which is accepted.
 * @param source The card that sends.
 * @param dest The card that receives.
 * @return The delay, in samples.
 */
static uint64_t own_delay(const mad_state *state, const mad_state_route *route,
                          const mad_state_card *source,
                          const mad_state_card *dest) {
    const uint64_t rate = state->rate;
    if (route->delay_request_us != 0) {
        return (route->delay_request_us * rate + SAMPLE_US / 2) / SAMPLE_US;
    }
    const uint64_t samples =
        (uint64_t)source->size_in_use * mad_rate_multiple(state->rate);
    const uint64_t time = (uint64_t)source->abilities.send_time_us +
                          network_time(state) + dest->abilities.receive_time_us;
    return samples * (1 + (uint64_t)dest->abilities.receive_frames) +
           (time * rate + SAMPLE_US - 1) / SAMPLE_US;
}

/**
 * The delay of a route, which is the longest one in its align group if it has
 * one.
 *
 * @param state The state, with its frame sizes worked out.
 * @param route The route, which is accepted.
 * @return The delay, in samples. Routes to or from a card that is not listed
 * do not count.
 */
static uint64_t full_delay(const mad_state *state,
                           const mad_state_route *route) {
    const bool is_alone = route->align_group == 0;
    const mad_state_route *first = is_alone ? route : state->routes;
    const size_t count = is_alone ? 1 : state->route_count;
    uint64_t longest = 0;
    for (size_t i = 0; i < count; ++i) {
        const mad_state_route *other = &first[i];
        if (other->align_group != route->align_group || other->refused) {
            continue;
        }
        const size_t from = find_card(state, other->source);
        const size_t to = find_card(state, other->dest);
        if (from == state->card_count || to == state->card_count) {
            continue;
        }
        const uint64_t delay =
            own_delay(state, other, &state->cards[from], &state->cards[to]);
        longest = delay > longest ? delay : longest;
    }
    return longest;
}

/**
 * Whether a card or its bridge can't be part of the system, so that no route
 * may lead to it or from it.
 *
 * @param card The card.
 * @return Whether that is so.
 */
static bool is_incompatible(const mad_state_card *card) {
    return (card->faults & (1U << (unsigned)MAD_FAULT_VERSION)) != 0;
}

/**
 * Whether the bridges at both ends of a route can do what it needs. An input
 * without a source needs nothing.
 *
 * @param state The state, with its frame sizes worked out.
 * @param route The route, which is accepted.
 * @return Whether they can.
 */
static bool is_possible(const mad_state *state, const mad_state_route *route) {
    if (route->source.value == 0) {
        return true;
    }
    const size_t from = find_card(state, route->source);
    const size_t to = find_card(state, route->dest);
    if (from == state->card_count || to == state->card_count ||
        is_incompatible(&state->cards[from]) ||
        is_incompatible(&state->cards[to])) {
        return false;
    }
    const mad_bridge_abilities *sends = &state->cards[from].abilities;
    const mad_bridge_abilities *receives = &state->cards[to].abilities;
    const uint8_t requested = state->cards[from].size_request;
    if (requested != 0 &&
        (requested > LARGEST_SIZE || requested < sends->min_size ||
         requested < receives->min_size)) {
        return false;
    }
    return full_delay(state, route) * SAMPLE_US <=
           (uint64_t)receives->max_delay_us * state->rate;
}

/**
 * Whether every accepted route is possible.
 *
 * @param state The state, with its frame sizes worked out.
 * @return Whether they all are.
 */
static bool all_are_possible(const mad_state *state) {
    for (size_t i = 0; i < state->route_count; ++i) {
        if (!state->routes[i].refused &&
            !is_possible(state, &state->routes[i])) {
            return false;
        }
    }
    return true;
}

/**
 * Accepts every route if they are all possible together, and otherwise changes
 * nothing.
 *
 * @param state The state to change. Its frame sizes are worked out either way.
 * @return Whether they are.
 */
static bool accept_all(mad_state *state) {
    uint8_t refused[(MAD_ROUTES_MAX + 7) / 8] = {};
    for (size_t i = 0; i < state->route_count; ++i) {
        if (state->routes[i].refused) {
            refused[i / 8] |= (uint8_t)(1U << (i % 8));
            state->routes[i].refused = false;
        }
    }
    set_sizes(state);
    if (all_are_possible(state)) {
        return true;
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        state->routes[i].refused = (refused[i / 8] & (1U << (i % 8))) != 0;
    }
    set_sizes(state);
    return false;
}

/**
 * Finds out one at a time which routes are possible.
 *
 * @internal
 * Refusing a route never makes another one worse. So once every route that has
 * become impossible has been refused, the rest can be tried in turn. That is
 * slow for hundreds of routes, but rarely needed: if no route has to be
 * refused, accept_all() comes to the same result.
 *
 * @param state The state to change, with its frame sizes worked out.
 */
static void accept_in_turn(mad_state *state) {
    for (size_t i = state->route_count; i-- > 0;) {
        mad_state_route *route = &state->routes[i];
        if (!route->refused && !is_possible(state, route)) {
            route->refused = true;
            set_sizes(state);
        }
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        mad_state_route *route = &state->routes[i];
        if (route->refused) {
            route->refused = false;
            set_sizes(state);
            route->refused = !all_are_possible(state);
        }
    }
    set_sizes(state);
}

/**
 *
 */
void mad_routes_plan(mad_state *state) {
    if (!accept_all(state)) {
        accept_in_turn(state);
    }
    for (size_t i = 0; i < state->route_count; ++i) {
        mad_state_route *route = &state->routes[i];
        const bool is_used = !route->refused && route->source.value != 0;
        route->delay = is_used ? (uint16_t)full_delay(state, route) : 0;
    }
}

/**
 *
 */
bool mad_routes_are_possible(mad_state *state) {
    set_sizes(state);
    return all_are_possible(state);
}

/**
 * Takes the source away from an input.
 *
 * @param route The input's entry.
 */
static void take_source(mad_state_route *route) {
    route->source.value = 0;
    route->delay_request_us = 0;
    route->delay = 0;
    route->refused = false;
}

/**
 *
 */
void mad_routes_clear(mad_state *state) {
    for (size_t i = 0; i < state->route_count; ++i) {
        take_source(&state->routes[i]);
    }
    mad_routes_remove_unused(state);
}

/**
 *
 */
void mad_routes_drop_card(mad_state *state, mad_handle handle) {
    for (size_t i = 0; i < state->route_count; ++i) {
        mad_state_route *route = &state->routes[i];
        const bool receives = route->dest.value == handle.value;
        if (receives) {
            route->align_group = 0;
        }
        if (receives || route->source.value == handle.value) {
            take_source(route);
        }
    }
    mad_routes_remove_unused(state);
}

/**
 *
 */
void mad_routes_remove_unused(mad_state *state) {
    uint16_t kept = 0;
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route route = state->routes[i];
        if (route.source.value != 0 || route.align_group != 0) {
            state->routes[kept++] = route;
        }
    }
    state->route_count = kept;
}
