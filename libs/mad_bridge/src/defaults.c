#include "mad_bridge/defaults.h"

#include <string.h>

#include "mad_bridge/registers.h"
#include "mad_bridge/routes.h"

/** The highest input that a card can have. */
static constexpr uint8_t LAST_INPUT = 15;

/**
 * What a card does in the default setup.
 */
typedef enum card_role : uint8_t {
    /** It sends a stream. */
    ROLE_SOURCE = 1 << 0,

    /** It receives streams. */
    ROLE_SINK = 1 << 1,

    /** It mixes streams. It is then nothing else. */
    ROLE_MIXER = 1 << 2,

    /** It changes a stream, so only a controller can place it. It is then
     * nothing else. */
    ROLE_PROCESSOR = 1 << 3
} card_role;

/**
 * What a card does in the default setup.
 *
 * @param card The card.
 * @return Any of card_role, combined.
 */
static unsigned roles_of(const mad_state_card *card) {
    const uint16_t caps = card->card.caps;
    if (!mad_card_is_compatible(card)) {
        return 0;
    }
    if ((caps & MAD_CAP_MIXER) != 0) {
        return ROLE_MIXER;
    }
    if ((caps & MAD_CAP_PROCESSOR) != 0) {
        return ROLE_PROCESSOR;
    }
    return ((caps & MAD_CAP_AUDIO_SOURCE) != 0 ? ROLE_SOURCE : 0U) |
           ((caps & MAD_CAP_AUDIO_SINK) != 0 ? ROLE_SINK : 0U);
}

/**
 * The mixer that routes lead to or from.
 *
 * @param state The state.
 * @return The mixer, or nullptr if there is none.
 */
static const mad_state_card *find_routed_mixer(const mad_state *state) {
    for (size_t i = 0; i < state->route_count; ++i) {
        if (state->routes[i].source.value == 0) {
            continue;
        }
        const mad_state_card *ends[] = {
            mad_state_find_handle(state, state->routes[i].dest),
            mad_state_find_handle(state, state->routes[i].source)};
        for (size_t j = 0; j < 2; ++j) {
            if (ends[j] != nullptr && roles_of(ends[j]) == ROLE_MIXER) {
                return ends[j];
            }
        }
    }
    return nullptr;
}

/**
 * The first mixer that works.
 *
 * @param state The state.
 * @return The mixer, or nullptr if there is none.
 */
static const mad_state_card *find_working_mixer(const mad_state *state) {
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *card = &state->cards[i];
        if (roles_of(card) == ROLE_MIXER && mad_card_works(card)) {
            return card;
        }
    }
    return nullptr;
}

/**
 * The mixer that the default setup uses.
 *
 * @param state The state.
 * @return The mixer, or nullptr if there is none.
 */
static const mad_state_card *find_mixer(const mad_state *state) {
    const mad_state_card *routed = find_routed_mixer(state);
    return routed != nullptr ? routed : find_working_mixer(state);
}

/**
 * The inputs of a card that can be used.
 *
 * @param card The card.
 * @return The highest of them, or 0 if there are none.
 */
static uint8_t last_input(const mad_state_card *card) {
    const uint8_t connected = (uint8_t)(card->card.input_count >> 8);
    const uint8_t provided = card->abilities.inputs;
    const uint8_t last = connected < provided ? connected : provided;
    return last < LAST_INPUT ? last : LAST_INPUT;
}

/**
 * How the inputs of a card are used.
 */
typedef struct input_use {
    /** The highest one that can be used. */
    uint8_t last;

    /** How many have a source. */
    uint8_t used;

    /** The route into each one, or nullptr. A route without a source only
     * holds the input's align group. */
    mad_state_route *routes[LAST_INPUT + 1];
} input_use;

/**
 * Finds out how the inputs of a card are used.
 *
 * @param state The state.
 * @param dest The card.
 * @return How they are used.
 */
static input_use examine_inputs(mad_state *state, const mad_state_card *dest) {
    input_use use = {.last = last_input(dest)};
    for (size_t i = 0; i < state->route_count; ++i) {
        mad_state_route *route = &state->routes[i];
        if (route->dest.value == dest->handle.value && route->input > 0 &&
            route->input <= use.last) {
            use.routes[route->input] = route;
            if (route->source.value != 0) {
                ++use.used;
            }
        }
    }
    return use;
}

/**
 * Finds an input for a source.
 *
 * @internal
 * A source that is there can take the place of one that is not. The other way
 * round is not possible, so adding routes comes to an end.
 *
 * @param state The state.
 * @param dest The card that receives.
 * @param use How its inputs are used.
 * @param source The card that sends.
 * @return The lowest input without a source, if the card can use another one at
 * once. Otherwise the lowest one whose source is absent. 0 if there is neither,
 * or if the source has an input already.
 */
static uint8_t pick_input(const mad_state *state, const mad_state_card *dest,
                          const input_use *use, const mad_state_card *source) {
    const bool has_spare = use->used < (dest->card.input_count & UINT8_MAX);
    uint8_t free = 0;
    uint8_t idle = 0;
    for (uint8_t input = use->last; input > 0; --input) {
        const mad_state_route *route = use->routes[input];
        if (route == nullptr || route->source.value == 0) {
            free = has_spare ? input : 0;
            continue;
        }
        if (route->source.value == source->handle.value) {
            return 0;
        }
        const mad_state_card *sends =
            mad_state_find_handle(state, route->source);
        if (source->present && (sends == nullptr || !sends->present)) {
            idle = input;
        }
    }
    return free != 0 ? free : idle;
}

/**
 * Whether the default setup routes one card to another.
 *
 * @param mixer The mixer in use, or nullptr.
 * @param dest The card that would receive.
 * @param source The card that would send.
 * @return Whether it does, if there is an input for it.
 */
static bool belongs(const mad_state_card *mixer, const mad_state_card *dest,
                    const mad_state_card *source) {
    if (mixer != nullptr && dest != mixer) {
        return source == mixer;
    }
    return source != dest && (roles_of(source) & ROLE_SOURCE) != 0;
}

/**
 * Adds the next route that a card is missing.
 *
 * @param state The state to change.
 * @param capacity The smallest CAPACITY in the system.
 * @param mixer The mixer in use, or nullptr.
 * @param dest The card that receives.
 * @param with_absent Whether to route absent sources as well.
 * @return Whether there was one.
 */
static bool add_route(mad_state *state, uint8_t capacity,
                      const mad_state_card *mixer, const mad_state_card *dest,
                      bool with_absent) {
    const input_use use = examine_inputs(state, dest);
    const mad_state_card *source = nullptr;
    uint8_t input = 0;
    for (size_t i = 0; input == 0 && i < state->card_count; ++i) {
        source = &state->cards[i];
        if ((with_absent || source->present || source == mixer) &&
            belongs(mixer, dest, source)) {
            input = pick_input(state, dest, &use, source);
        }
    }
    if (input == 0) {
        return false;
    }
    mad_state_route *route = use.routes[input];
    if (route == nullptr) {
        if (state->route_count == MAD_ROUTES_MAX ||
            !mad_capacity_allows(capacity, 0, 0,
                                 (size_t)state->route_count + 1)) {
            return false;
        }
        route = &state->routes[state->route_count++];
        memset(route, 0, sizeof *route);
        route->dest = dest->handle;
        route->input = input;
    }
    route->source = source->handle;
    route->delay_request_us = 0;
    // mad_routes_plan() finds out whether it is possible.
    route->refused = true;
    return true;
}

/**
 *
 */
bool mad_defaults_are_used(const mad_state *state) {
    return state->on && state->defaults_apply &&
           (state->host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
}

/**
 *
 */
bool mad_card_works(const mad_state_card *card) {
    const unsigned harmless = 1U << (unsigned)MAD_FAULT_NO_STREAM;
    return card->present && card->ready && (card->faults & ~harmless) == 0;
}

/**
 *
 */
bool mad_card_is_compatible(const mad_state_card *card) {
    return card->card.contract >> 11 == MAD_CONTRACT_MAJOR &&
           (card->faults & (1U << (unsigned)MAD_FAULT_VERSION)) == 0;
}

/**
 * Whether any input has a source.
 *
 * @param state The state.
 * @return Whether one has.
 */
static bool has_sources(const mad_state *state) {
    for (size_t i = 0; i < state->route_count; ++i) {
        if (state->routes[i].source.value != 0) {
            return true;
        }
    }
    return false;
}

/**
 * @internal
 * A setup that begins from nothing is for every card, even absent ones. After
 * that, an absent source is left alone until it returns.
 *
 * Each card gets one route at a time, so that every sink has something to play
 * if there is not enough room for all of them.
 */
void mad_defaults_add_routes(mad_state *state, uint8_t capacity,
                             mad_handle new_mixer) {
    const mad_state_card *routed = find_routed_mixer(state);
    const mad_state_card *mixer =
        routed != nullptr ? routed : find_working_mixer(state);
    if (routed != nullptr && !mad_card_works(routed) && new_mixer.value != 0) {
        mixer = mad_state_find_handle(state, new_mixer);
    }
    if (mixer != routed) {
        mad_routes_clear(state);
    }

    const bool is_first = !has_sources(state);
    bool added = true;
    while (added) {
        added = false;
        for (size_t i = 0; i < state->card_count; ++i) {
            const mad_state_card *dest = &state->cards[i];
            if (dest == mixer || (roles_of(dest) & ROLE_SINK) != 0) {
                added |= add_route(state, capacity, mixer, dest, is_first);
            }
        }
    }
}

/**
 *
 */
mad_defaults mad_defaults_for(const mad_state *state,
                              const mad_state_card *card) {
    mad_defaults wanted = {};
    const unsigned roles = roles_of(card);
    const bool is_spare = roles == ROLE_MIXER && find_mixer(state) != card;
    wanted.enable =
        mad_card_is_compatible(card) && !is_spare && roles != ROLE_PROCESSOR
            ? 1
            : 0;
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        if (route->dest.value == card->handle.value &&
            route->source.value != 0) {
            wanted.input_enable |= (uint16_t)(1U << (route->input - 1U));
        }
    }
    return wanted;
}
