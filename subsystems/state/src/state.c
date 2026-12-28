#include "state/state.h"

#include <string.h>

#include "data.h"
#include "wire/bytes.h"
#include "wire/frame.h"

/** Bytes in the system values, which come first. */
static constexpr size_t SYSTEM_SIZE = 16;

/** Bytes in a card entry. */
static constexpr size_t CARD_SIZE = 40;

/** Bytes in a route entry. */
static constexpr size_t ROUTE_SIZE = 12;

/** Bytes in a settings entry: a handle and the settings. */
static constexpr size_t SETTINGS_SIZE = 2 + MAD_SETTINGS_SIZE;

/** Bytes before the data in a STATE message. */
static constexpr size_t PART_HEADER_SIZE = 28;

/** Bits of the SYSTEM_FLAGS field. */
enum system_flag {
    /** The system is on. */
    SYSTEM_ON = 1 << 0,
    /** Defaults apply. */
    SYSTEM_DEFAULTS_APPLY = 1 << 1,
    /** The state is new. */
    SYSTEM_STATE_IS_NEW = 1 << 2,
    /** The state is chosen. */
    SYSTEM_STATE_IS_CHOSEN = 1 << 3
};

/** Bits of the CARD_FLAGS field. */
enum card_flag {
    /** The card is there. */
    CARD_PRESENT = 1 << 0,
    /** The card is READY. */
    CARD_READY = 1 << 1
};

/** Bits of the ROUTE_FLAGS field. */
enum route_flag {
    /** The route has been refused. */
    ROUTE_REFUSED = 1 << 0
};

/**
 * The part of the encoded state that is being written.
 */
typedef struct mad_window {
    /** Where the part starts, counted from the start of the state. */
    size_t from;

    /** Bytes in the part. */
    size_t size;

    /** Where to write it. */
    uint8_t *out;
} mad_window;

/**
 * Writes whatever falls inside the window.
 *
 * @param window The window.
 * @param at Where the piece starts, counted from the start of the state.
 * @param piece What to write.
 * @param size Bytes in the piece.
 */
static void put_piece(const mad_window *window, size_t at, const uint8_t *piece,
                      size_t size) {
    for (size_t i = 0; i < size; ++i) {
        const size_t place = at + i;
        if (place >= window->from && place < window->from + window->size) {
            window->out[place - window->from] = piece[i];
        }
    }
}

/**
 * Whether any of a piece falls inside the window.
 *
 * @param window The window.
 * @param at Where the piece starts, counted from the start of the state.
 * @param size Bytes in the piece.
 * @return Whether it is worth writing.
 */
static bool overlaps(const mad_window *window, size_t at, size_t size) {
    return at < window->from + window->size && at + size > window->from;
}

/**
 * Writes the system values.
 *
 * @param at Where to write them.
 * @param state The state.
 * @param settings_count How many settings entries are sent with it.
 */
static void put_system(uint8_t *at, const mad_state *state,
                       size_t settings_count) {
    memset(at, 0, SYSTEM_SIZE);
    mad_put_u16(at, state->rate);
    mad_put_u16(at + 2, state->rate_request);
    mad_put_u16(at + 4, state->host_status);
    mad_put_u16(at + 6, state->network_time_us);
    at[8] = (uint8_t)((state->on ? SYSTEM_ON : 0) |
                      (state->defaults_apply ? SYSTEM_DEFAULTS_APPLY : 0) |
                      (state->is_new ? SYSTEM_STATE_IS_NEW : 0) |
                      (state->is_chosen ? SYSTEM_STATE_IS_CHOSEN : 0));
    mad_put_u16(at + 10, state->card_count);
    mad_put_u16(at + 12, state->route_count);
    mad_put_u16(at + 14, (uint16_t)settings_count);
}

/**
 * Writes a card entry.
 *
 * @param at Where to write it.
 * @param card The card.
 */
static void put_card(uint8_t *at, const mad_state_card *card) {
    memset(at, 0, CARD_SIZE);
    mad_put_id(at, card->bridge);
    mad_put_u16(at + 6, card->handle.value);
    mad_put_declared(at + 8, &card->card, &card->abilities);
    mad_put_u16(at + 32, card->faults);
    mad_put_u16(at + 34, card->restarts);
    at[36] = (uint8_t)((card->present ? CARD_PRESENT : 0) |
                       (card->ready ? CARD_READY : 0));
    at[37] = card->size_request;
    at[38] = card->size_in_use;
}

/**
 * Reads what put_card() writes.
 *
 * @param at Where to read it.
 * @param card Where to put the card.
 */
static void get_card(const uint8_t *at, mad_state_card *card) {
    card->bridge = mad_get_id(at);
    card->handle.value = mad_get_u16(at + 6);
    mad_get_declared(at + 8, &card->card, &card->abilities);
    card->faults = mad_get_u16(at + 32);
    card->restarts = mad_get_u16(at + 34);
    card->present = (at[36] & CARD_PRESENT) != 0;
    card->ready = (at[36] & CARD_READY) != 0;
    card->size_request = at[37];
    card->size_in_use = at[38];
}

/**
 * Writes a route entry.
 *
 * @param at Where to write it.
 * @param route The route.
 */
static void put_route(uint8_t *at, const mad_state_route *route) {
    memset(at, 0, ROUTE_SIZE);
    mad_put_u16(at, route->dest.value);
    at[2] = route->input;
    at[3] = route->align_group;
    mad_put_u16(at + 4, route->source.value);
    mad_put_u16(at + 6, route->delay_request_us);
    mad_put_u16(at + 8, route->delay);
    at[10] = route->refused ? ROUTE_REFUSED : 0;
}

/**
 * Reads what put_route() writes.
 *
 * @param at Where to read it.
 * @param route Where to put the route.
 */
static void get_route(const uint8_t *at, mad_state_route *route) {
    route->dest.value = mad_get_u16(at);
    route->input = at[2];
    route->align_group = at[3];
    route->source.value = mad_get_u16(at + 4);
    route->delay_request_us = mad_get_u16(at + 6);
    route->delay = mad_get_u16(at + 8);
    route->refused = (at[10] & ROUTE_REFUSED) != 0;
}

/**
 * How many settings entries are sent with a state.
 *
 * @param state The state.
 * @param settings The settings, or nullptr for none.
 * @return The number of entries.
 */
static size_t count_settings(const mad_state *state,
                             const mad_settings_list *settings) {
    size_t count = 0;
    for (size_t i = 0; settings != nullptr && i < state->card_count; ++i) {
        count += settings->of_card[i] != nullptr ? 1 : 0;
    }
    return count;
}

/**
 * Bytes in a state once it is written.
 *
 * @param state The state.
 * @param settings The settings to send with it, or nullptr for none.
 * @return The size.
 */
static size_t written_size(const mad_state *state,
                           const mad_settings_list *settings) {
    return SYSTEM_SIZE + (size_t)state->card_count * CARD_SIZE +
           (size_t)state->route_count * ROUTE_SIZE +
           count_settings(state, settings) * SETTINGS_SIZE;
}

/**
 * Writes those settings entries that fall inside a window.
 *
 * @internal
 * An entry can be split between two parts, and change before the second one is
 * sent. Every field starts at an even offset and every full part has an even
 * size, so each register is still either the old one or the new one.
 *
 * @param state The state that they are sent with.
 * @param settings The settings.
 * @param at Where they start, counted from the start of the state.
 * @param window Which part, and where to write it.
 */
static void put_settings_entries(const mad_state *state,
                                 const mad_settings_list *settings, size_t at,
                                 const mad_window *window) {
    uint8_t piece[SETTINGS_SIZE];
    for (size_t i = 0; i < state->card_count; ++i) {
        if (settings->of_card[i] == nullptr) {
            continue;
        }
        if (overlaps(window, at, SETTINGS_SIZE)) {
            mad_put_u16(piece, state->cards[i].handle.value);
            mad_put_settings(piece + 2, settings->of_card[i]);
            put_piece(window, at, piece, SETTINGS_SIZE);
        }
        at += SETTINGS_SIZE;
    }
}

/**
 * Writes part of a state.
 *
 * @param state The state.
 * @param settings The settings to send with it, or nullptr for none.
 * @param window Which part, and where to write it.
 */
static void put_window(const mad_state *state,
                       const mad_settings_list *settings,
                       const mad_window *window) {
    uint8_t piece[CARD_SIZE];
    put_system(piece, state, count_settings(state, settings));
    put_piece(window, 0, piece, SYSTEM_SIZE);

    size_t at = SYSTEM_SIZE;
    for (size_t i = 0; i < state->card_count; ++i, at += CARD_SIZE) {
        if (overlaps(window, at, CARD_SIZE)) {
            put_card(piece, &state->cards[i]);
            put_piece(window, at, piece, CARD_SIZE);
        }
    }
    for (size_t i = 0; i < state->route_count; ++i, at += ROUTE_SIZE) {
        if (overlaps(window, at, ROUTE_SIZE)) {
            put_route(piece, &state->routes[i]);
            put_piece(window, at, piece, ROUTE_SIZE);
        }
    }
    if (settings != nullptr) {
        put_settings_entries(state, settings, at, window);
    }
}

/**
 *
 */
uint8_t mad_state_part_count(const mad_state *state,
                             const mad_settings_list *settings) {
    return (uint8_t)((written_size(state, settings) + MAD_STATE_PART_SIZE - 1) /
                     MAD_STATE_PART_SIZE);
}

/**
 *
 */
size_t mad_write_state_frame(const mad_state *state,
                             const mad_settings_list *settings, uint8_t part,
                             const mad_state_envelope *envelope,
                             uint8_t *bytes) {
    const size_t from = (size_t)part * MAD_STATE_PART_SIZE;
    const size_t left = written_size(state, settings) - from;
    const size_t size = left < MAD_STATE_PART_SIZE ? left : MAD_STATE_PART_SIZE;

    const bool to_all = mad_bridge_id_is_none(envelope->to);
    const mad_frame_header header = {
        .to = to_all ? MAD_CONTROL_TO_ALL : envelope->to,
        .from = envelope->from,
        .type = to_all ? MAD_FRAME_REQUEST : MAD_FRAME_REPLY,
        .message = to_all ? MAD_MESSAGE_STATE : MAD_MESSAGE_GET_STATE,
        .result = MAD_RESULT_SUCCESS,
        .request_id = to_all ? 0 : envelope->request_id,
        .length = (uint16_t)(PART_HEADER_SIZE + size)};
    uint8_t *body = mad_put_frame_header(bytes, &header);

    mad_put_version(body, &state->version);
    mad_put_u64(body + 16, state->apply_at.ns);
    body[24] = part;
    body[25] = mad_state_part_count(state, settings);
    mad_put_u16(body + 26, 0);

    const mad_window window = {from, size, body + PART_HEADER_SIZE};
    put_window(state, settings, &window);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE +
           PART_HEADER_SIZE + size;
}

/**
 *
 */
size_t mad_write_no_state_frame(const mad_state_envelope *envelope,
                                uint8_t *bytes) {
    const mad_frame_header header = {.to = envelope->to,
                                     .from = envelope->from,
                                     .type = MAD_FRAME_REPLY,
                                     .message = MAD_MESSAGE_GET_STATE,
                                     .result = MAD_RESULT_REFUSED,
                                     .request_id = envelope->request_id};
    mad_put_frame_header(bytes, &header);
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
}

/**
 *
 */
bool mad_read_state_part(const uint8_t *body, size_t size,
                         mad_state_part *part) {
    if (size <= PART_HEADER_SIZE ||
        size > PART_HEADER_SIZE + MAD_STATE_PART_SIZE) {
        return false;
    }
    part->version = mad_get_version(body);
    part->apply_at.ns = mad_get_u64(body + 16);
    part->part = body[24];
    part->parts = body[25];
    part->data = body + PART_HEADER_SIZE;
    part->size = size - PART_HEADER_SIZE;
    const bool is_last = part->part + 1 == part->parts;
    return part->part < part->parts &&
           (is_last || part->size == MAD_STATE_PART_SIZE) &&
           !mad_state_version_is_none(part->version);
}

/**
 *
 */
bool mad_capacity_allows(uint8_t capacity, size_t bridges, size_t cards,
                         size_t routes) {
    return bridges <= MAD_BRIDGES_PER_STEP * capacity &&
           cards <= MAD_CARDS_PER_STEP * capacity &&
           routes <= MAD_ROUTES_PER_STEP * capacity;
}

/**
 *
 */
bool mad_state_part_fits(const mad_state_part *part, uint8_t capacity) {
    if (part->parts > MAD_STATE_PARTS_MAX) {
        return false;
    }
    return part->part != 0 || part->size < SYSTEM_SIZE ||
           mad_state_data_fits(part->data, part->size, capacity);
}

/**
 *
 */
bool mad_read_state(const uint8_t *data, size_t size, mad_state *state) {
    if (size < SYSTEM_SIZE) {
        return false;
    }
    const uint16_t cards = mad_get_u16(data + 10);
    const uint16_t routes = mad_get_u16(data + 12);
    const uint16_t settings = mad_get_u16(data + 14);
    if (cards > MAD_CARDS_MAX || routes > MAD_ROUTES_MAX ||
        size != SYSTEM_SIZE + (size_t)cards * CARD_SIZE +
                    (size_t)routes * ROUTE_SIZE +
                    (size_t)settings * SETTINGS_SIZE) {
        return false;
    }

    state->rate = mad_get_u16(data);
    state->rate_request = mad_get_u16(data + 2);
    state->host_status = mad_get_u16(data + 4);
    state->network_time_us = mad_get_u16(data + 6);
    state->on = (data[8] & SYSTEM_ON) != 0;
    state->defaults_apply = (data[8] & SYSTEM_DEFAULTS_APPLY) != 0;
    state->is_new = mad_state_data_is_new(data, size);
    state->is_chosen = mad_state_data_is_chosen(data, size);
    state->card_count = cards;
    state->route_count = routes;

    const uint8_t *at = data + SYSTEM_SIZE;
    for (size_t i = 0; i < cards; ++i, at += CARD_SIZE) {
        get_card(at, &state->cards[i]);
    }
    for (size_t i = 0; i < routes; ++i, at += ROUTE_SIZE) {
        get_route(at, &state->routes[i]);
    }
    return true;
}

/**
 *
 */
bool mad_state_data_is_new(const uint8_t *data, size_t size) {
    return size >= SYSTEM_SIZE && (data[8] & SYSTEM_STATE_IS_NEW) != 0;
}

/**
 *
 */
bool mad_state_data_is_chosen(const uint8_t *data, size_t size) {
    return size >= SYSTEM_SIZE && (data[8] & SYSTEM_STATE_IS_CHOSEN) != 0 &&
           !mad_state_data_is_new(data, size);
}

/**
 *
 */
bool mad_state_data_fits(const uint8_t *data, size_t size, uint8_t capacity) {
    return size >= SYSTEM_SIZE &&
           mad_capacity_allows(capacity, 0, mad_get_u16(data + 10),
                               mad_get_u16(data + 12));
}

/**
 *
 */
bool mad_read_state_card(const uint8_t *data, size_t size, size_t index,
                         mad_state_card *card) {
    const size_t at = SYSTEM_SIZE + index * CARD_SIZE;
    if (size < at + CARD_SIZE || index >= mad_get_u16(data + 10)) {
        return false;
    }
    get_card(data + at, card);
    return true;
}

/**
 *
 */
bool mad_read_state_settings(const uint8_t *data, size_t size, size_t index,
                             mad_handle *handle, mad_card_settings *settings) {
    if (size < SYSTEM_SIZE || index >= mad_get_u16(data + 14)) {
        return false;
    }
    const size_t at = SYSTEM_SIZE + (size_t)mad_get_u16(data + 10) * CARD_SIZE +
                      (size_t)mad_get_u16(data + 12) * ROUTE_SIZE +
                      index * SETTINGS_SIZE;
    if (size < at + SETTINGS_SIZE) {
        return false;
    }
    handle->value = mad_get_u16(data + at);
    mad_get_settings(data + at + 2, settings);
    return true;
}

/**
 *
 */
const mad_state_card *mad_state_find_card(const mad_state *state,
                                          mad_bridge_id bridge) {
    for (size_t i = 0; i < state->card_count; ++i) {
        if (mad_bridge_id_compare(state->cards[i].bridge, bridge) == 0) {
            return &state->cards[i];
        }
    }
    return nullptr;
}

/**
 *
 */
const mad_state_card *mad_state_find_handle(const mad_state *state,
                                            mad_handle handle) {
    for (size_t i = 0; i < state->card_count; ++i) {
        if (state->cards[i].handle.value == handle.value) {
            return &state->cards[i];
        }
    }
    return nullptr;
}

/**
 *
 */
const mad_state_route *mad_state_find_route(const mad_state *state,
                                            mad_handle dest, uint16_t input) {
    for (size_t i = 0; i < state->route_count; ++i) {
        const mad_state_route *route = &state->routes[i];
        if (route->dest.value == dest.value && route->input == input) {
            return route;
        }
    }
    return nullptr;
}

/**
 * @internal
 * Compares what would be sent, because the structs have unused bytes
 * between their fields.
 */
bool mad_state_card_equal(const mad_state_card *a, const mad_state_card *b) {
    uint8_t a_bytes[CARD_SIZE];
    uint8_t b_bytes[CARD_SIZE];
    put_card(a_bytes, a);
    put_card(b_bytes, b);
    return memcmp(a_bytes, b_bytes, CARD_SIZE) == 0;
}
