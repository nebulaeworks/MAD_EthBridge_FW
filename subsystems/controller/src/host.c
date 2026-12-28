#include "host.h"

#include "audio/audio.h"
#include "contract/host_registers.h"
#include "contract/registers.h"
#include "rules/defaults.h"

/** Sample rates are in units of 100 Hz, so this many microseconds at a rate of
 * 1 make one sample. */
static constexpr uint32_t SAMPLE_US = 10'000;

/** What CARD_INDEX reads if the selected card is not there any more. */
static constexpr uint16_t NO_INDEX = UINT16_MAX;

/**
 * The time that a number of samples takes.
 *
 * @param samples The number of samples.
 * @param rate The sample rate, in units of 100 Hz.
 * @return The time in microseconds, rounded up.
 */
static uint16_t time_of(uint16_t samples, uint16_t rate) {
    if (rate == 0) {
        return 0;
    }
    const uint32_t time = (samples * SAMPLE_US + rate - 1U) / rate;
    return time < UINT16_MAX ? (uint16_t)time : UINT16_MAX;
}

/**
 * Counts the cards that are present.
 *
 * @param state The state.
 * @return How many there are.
 */
static uint16_t count_cards(const mad_state *state) {
    uint16_t count = 0;
    for (size_t i = 0; i < state->card_count; ++i) {
        if (state->cards[i].present) {
            ++count;
        }
    }
    return count;
}

/**
 * Finds a present card by its place among them.
 *
 * @param state The state.
 * @param index Its place, from 0.
 * @return The card, or nullptr if there are not that many.
 */
static const mad_state_card *find_present(const mad_state *state,
                                          uint16_t index) {
    uint16_t before = 0;
    for (size_t i = 0; i < state->card_count; ++i) {
        if (state->cards[i].present && before++ == index) {
            return &state->cards[i];
        }
    }
    return nullptr;
}

/**
 * The card that a controller has selected. That is the first one until it
 * selects another.
 *
 * @param state The state.
 * @param selection Its selections.
 * @return The card, or nullptr if it is not there.
 */
static const mad_state_card *find_selected(const mad_state *state,
                                           const mad_selection *selection) {
    if (!selection->has_card) {
        return find_present(state, 0);
    }
    const mad_state_card *card = mad_state_find_handle(state, selection->card);
    return card != nullptr && card->present ? card : nullptr;
}

/**
 * The place of a card among those that are present.
 *
 * @param state The state.
 * @param card The card, or nullptr.
 * @return Its place, from 0, or NO_INDEX.
 */
static uint16_t index_of(const mad_state *state, const mad_state_card *card) {
    uint16_t before = 0;
    for (size_t i = 0; i < state->card_count; ++i) {
        if (&state->cards[i] == card) {
            return before;
        }
        if (state->cards[i].present) {
            ++before;
        }
    }
    return NO_INDEX;
}

/**
 * Whether the routes into every card all have equal delays.
 *
 * @param state The state.
 * @return Whether they have.
 */
static bool is_aligned(const mad_state *state) {
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        for (size_t j = 0; j < i; ++j) {
            const mad_state_route *other = &state->routes[j];
            if (route->dest.value == other->dest.value && route->delay != 0 &&
                other->delay != 0 && route->delay != other->delay) {
                return false;
            }
        }
    }
    return true;
}

/**
 * Works out T_FLAGS.
 *
 * @param world What the controller's bridge knows.
 * @return The flags.
 */
static uint16_t transport_flags(const mad_controller_world *world) {
    bool hot_plug = world->abilities->hot_plug;
    bool aux_power = world->abilities->aux_power;
    for (size_t i = 0; i < world->peers->count; ++i) {
        const mad_peer *peer = &world->peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            peer->described) {
            hot_plug &= peer->message.abilities.hot_plug;
            aux_power &= peer->message.abilities.aux_power;
        }
    }
    const bool aligned = is_aligned(&world->store->current);
    return (uint16_t)(MAD_TRANSPORT_ROUTABLE |
                      (aligned ? MAD_TRANSPORT_ALIGNED : 0) |
                      (hot_plug ? MAD_TRANSPORT_HOT_PLUG : 0) |
                      (aux_power ? MAD_TRANSPORT_AUX_POWER : 0));
}

/**
 * The longest delay of any route.
 *
 * @param state The state.
 * @return The delay, in samples.
 */
static uint16_t longest_delay(const mad_state *state) {
    uint16_t longest = 0;
    for (size_t i = 0; i < state->route_count; ++i) {
        const uint16_t delay = state->routes[i].delay;
        longest = delay > longest ? delay : longest;
    }
    return longest;
}

/**
 * The rates that every enabled audio card can use, and its bridge as well.
 *
 * @param world What the controller's bridge knows.
 * @return The rates, in the format of RATES.
 */
static uint16_t common_rates(const mad_controller_world *world) {
    const mad_state *state = &world->store->current;
    uint16_t rates = UINT16_MAX;
    bool any = false;
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *card = &state->cards[i];
        const mad_card_settings *settings = mad_remembered_settings_find(
            world->remembered_settings, &world->remembered_settings_world,
            card->bridge, card->card.id);
        if (card->present && mad_card_is_compatible(card) &&
            (card->card.caps & MAD_CAPS_AUDIO) != 0 && settings != nullptr &&
            settings->enable != 0) {
            any = true;
            rates &= card->card.rates & card->abilities.rates;
        }
    }
    return any ? rates | MAD_RATE_48000 : MAD_RATE_48000;
}

/**
 * The lowest fault reason of a card.
 *
 * @param card The card.
 * @return The reason, or 0 if it has no fault.
 */
static uint16_t lowest_fault(const mad_state_card *card) {
    uint16_t reason = 0;
    while (card->faults != 0 && (card->faults & (1U << reason)) == 0) {
        ++reason;
    }
    return reason;
}

/**
 * Reads a register that is about the selected card.
 *
 * @param world What the controller's bridge knows.
 * @param selection The controller's selections.
 * @param address The register.
 * @return Its value, or 0 if it is not one of those.
 */
static uint16_t read_card(const mad_controller_world *world,
                          const mad_selection *selection, uint8_t address) {
    const mad_state *state = &world->store->current;
    const mad_state_card *card = find_selected(state, selection);
    if (address == MAD_HOST_REG_CARD_INDEX) {
        return index_of(state, card);
    }
    if (card == nullptr) {
        return 0;
    }
    switch (address) {
    case MAD_HOST_REG_T_INPUTS:
        return card->abilities.inputs;
    case MAD_HOST_REG_T_RATES:
        return card->abilities.rates;
    case MAD_HOST_REG_CARD_FAULT:
        return lowest_fault(card);
    case MAD_HOST_REG_CARD_HANDLE:
        return card->handle.value;
    default:
        return 0;
    }
}

/**
 * Reads a register that says how an input has been doing.
 *
 * @param world What the controller's bridge knows.
 * @param route The input's route.
 * @param address The register.
 * @return Its value, or 0 if it is not one of those, or nothing has been
 * reported about this route.
 */
static uint16_t read_report(const mad_controller_world *world,
                            const mad_state_route *route, uint8_t address) {
    if (route->refused && address == MAD_HOST_REG_INPUT_STATUS) {
        return MAD_INPUT_REFUSED;
    }
    const mad_input_report *report = mad_streams_find(world->streams, route);
    if (report == nullptr) {
        return 0;
    }
    switch (address) {
    case MAD_HOST_REG_LATE_COUNT:
        return report->late_count;
    case MAD_HOST_REG_LOST_COUNT:
        return report->lost_count;
    case MAD_HOST_REG_MARGIN:
        return report->margin_us;
    case MAD_HOST_REG_INPUT_STATUS:
        return report->status;
    default:
        return 0;
    }
}

/**
 * Reads a register that is about the selected input.
 *
 * @param world What the controller's bridge knows.
 * @param selection The controller's selections.
 * @param address The register.
 * @return Its value, or 0 if it is not one of those.
 */
static uint16_t read_input(const mad_controller_world *world,
                           const mad_selection *selection, uint8_t address) {
    const mad_state *current = &world->store->current;
    const mad_state *held = mad_store_held(world->store);
    const bool is_request = address == MAD_HOST_REG_SIZE_REQUEST ||
                            address == MAD_HOST_REG_DELAY_REQUEST ||
                            address == MAD_HOST_REG_ALIGN_GROUP;
    const mad_state *state = is_request ? held : current;
    const mad_state_route *route = mad_state_find_route(
        state, selection->route_dest, selection->route_input);
    if (route == nullptr) {
        return 0;
    }
    const mad_state_card *source = mad_state_find_handle(state, route->source);
    switch (address) {
    case MAD_HOST_REG_ROUTE_SOURCE:
        return route->source.value;
    case MAD_HOST_REG_SIZE_REQUEST:
        return source != nullptr ? source->size_request : 0;
    case MAD_HOST_REG_SIZE_IN_USE:
        return source != nullptr ? source->size_in_use : 0;
    case MAD_HOST_REG_DELAY_REQUEST:
        return route->delay_request_us;
    case MAD_HOST_REG_DELAY_IN_USE:
        return time_of(route->delay, state->rate);
    case MAD_HOST_REG_ALIGN_GROUP:
        return route->align_group;
    default:
        return read_report(world, route, address);
    }
}

/**
 *
 */
bool mad_host_select_card(const mad_controller_world *world,
                          mad_selection *selection, uint16_t index) {
    const mad_state_card *card = find_present(&world->store->current, index);
    if (card == nullptr) {
        return false;
    }
    selection->has_card = true;
    selection->card = card->handle;
    return true;
}

/**
 *
 */
uint16_t mad_host_read(const mad_controller_world *world,
                       const mad_selection *selection, uint8_t address) {
    const mad_state *current = &world->store->current;
    const mad_state *held = mad_store_held(world->store);
    const mad_state_card *own =
        mad_state_find_card(current, world->remembered_settings_world.own);
    switch (address) {
    case MAD_HOST_REG_ID:
        return MAD_HOST_ID_VALUE;
    case MAD_HOST_REG_VERSION:
        return world->firmware_version;
    case MAD_HOST_REG_STATUS:
        return world->host_status;
    case MAD_HOST_REG_RATE_REQUEST:
        return held->rate_request;
    case MAD_HOST_REG_RATE_IN_USE:
        return current->rate;
    case MAD_HOST_REG_CONTRACT:
        return MAD_VERSION_CODE(MAD_CONTRACT_MAJOR, 0, 0);
    case MAD_HOST_REG_T_FLAGS:
        return transport_flags(world);
    case MAD_HOST_REG_T_LATENCY:
        return time_of(longest_delay(current), current->rate);
    case MAD_HOST_REG_COMMON_RATES:
        return common_rates(world);
    case MAD_HOST_REG_SELF_HANDLE:
        return own != nullptr ? own->handle.value : 0;
    case MAD_HOST_REG_CARD_COUNT:
        return count_cards(current);
    case MAD_HOST_REG_ROUTE_DEST:
        return selection->route_dest.value;
    case MAD_HOST_REG_ROUTE_INPUT:
        return selection->route_input;
    case MAD_HOST_REG_NETWORK_TIME:
        return held->network_time_us;
    default:
        return address < MAD_HOST_REG_ROUTE_DEST
                   ? read_card(world, selection, address)
                   : read_input(world, selection, address);
    }
}
