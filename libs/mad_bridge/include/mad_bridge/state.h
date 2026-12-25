/**
 * @file
 * The shared state: everything another bridge needs to take over as
 * coordinator, and how it is split into STATE and GET_STATE messages.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MAD_CAPACITY
/** The largest CAPACITY that a bridge can declare, 1-45. It decides how much
 * memory a bridge needs. Define it when building to change it, to the same
 * value for everything that uses the library. */
#define MAD_CAPACITY 4
#endif

static_assert(MAD_CAPACITY >= 1 && MAD_CAPACITY <= 45,
              "MAD_CAPACITY has to be from 1 to 45");

/** Bridges that a system can have for each step of CAPACITY. */
constexpr size_t MAD_BRIDGES_PER_STEP = 16;

/** Cards that a state can list for each step, including absent ones. */
constexpr size_t MAD_CARDS_PER_STEP = 16;

/** Routes that a state can hold for each step. */
constexpr size_t MAD_ROUTES_PER_STEP = 64;

/** Cards that there is memory for. */
constexpr size_t MAD_CARDS_MAX = MAD_CARDS_PER_STEP * MAD_CAPACITY;

/** Routes that there is memory for. */
constexpr size_t MAD_ROUTES_MAX = MAD_ROUTES_PER_STEP * MAD_CAPACITY;

/** Bytes of a state that fit in one frame. */
constexpr size_t MAD_STATE_PART_SIZE = 458;

/** Bytes in the largest state, with settings entries for every card. */
constexpr size_t MAD_STATE_BYTES_MAX =
    16 + 40 * MAD_CARDS_MAX + 12 * MAD_ROUTES_MAX + 72 * MAD_CARDS_MAX;

/** Parts in the largest state. */
constexpr size_t MAD_STATE_PARTS_MAX =
    (MAD_STATE_BYTES_MAX + MAD_STATE_PART_SIZE - 1) / MAD_STATE_PART_SIZE;

/**
 * Bits of HOST_STATUS that the shared state uses so far.
 */
typedef enum mad_host_status_bit : uint16_t {
    /** The sample rate is changing, and every card is muted. */
    MAD_HOST_RATE_CHANGING = 1 << 0,

    /** The sample rate that was requested is not in use. */
    MAD_HOST_RATE_NOT_USED = 1 << 3,

    /** Startup is complete. */
    MAD_HOST_STARTUP_COMPLETE = 1 << 5,

    /** The bridge is cut off. Never set in the shared state, because each
     * bridge has its own. */
    MAD_HOST_CUT_OFF = 1 << 6,

    /** The system is full, and a card has been left out of it. */
    MAD_HOST_FULL = 1 << 7
} mad_host_status_bit;

/**
 * What the shared state says about one card.
 */
typedef struct mad_state_card {
    /** The bridge it is plugged into. */
    mad_bridge_id bridge;

    /** Its handle. */
    mad_handle handle;

    /** What it is. */
    mad_card_identity card;

    /** What its bridge can do. */
    mad_bridge_abilities abilities;

    /** Bit n is set for card fault reason n. */
    uint16_t faults;

    /** Changes whenever the card or its bridge restarts. */
    uint16_t restarts;

    /** Whether it is there. An absent card keeps its entry. */
    bool present;

    /** Whether it is READY. */
    bool ready;

    /** The frame size a user asked for, or 0. */
    uint8_t size_request;

    /** The frame size of its stream. */
    uint8_t size_in_use;
} mad_state_card;

/**
 * What the shared state says about one input.
 */
typedef struct mad_state_route {
    /** The card that receives. */
    mad_handle dest;

    /** Its input, 1-15. */
    uint8_t input;

    /** Its align group, or 0. */
    uint8_t align_group;

    /** The card that sends, or 0 for no route. */
    mad_handle source;

    /** The delay a user asked for in microseconds, or 0. */
    uint16_t delay_request_us;

    /** The delay in use, in samples. */
    uint16_t delay;

    /** Whether the route has been refused. */
    bool refused;
} mad_state_route;

/**
 * The shared state.
 */
typedef struct mad_state {
    /** Which version this is. All zeros means there is no state. */
    mad_state_version version;

    /** When every bridge is to apply it. */
    mad_shared_time apply_at;

    /** The sample rate, in units of 100 Hz. */
    uint16_t rate;

    /** The sample rate a user asked for, or 0. */
    uint16_t rate_request;

    /** See mad_host_status_bit. */
    uint16_t host_status;

    /** The network time a user asked for in microseconds, or 0. */
    uint16_t network_time_us;

    /** Whether the system is on. */
    bool on;

    /** Whether the default setup still applies. */
    bool defaults_apply;

    /** Whether it is new, rather than established. */
    bool is_new;

    /** Whether a user has decided on it. Never set in a new one. */
    bool is_chosen;

    /** Entries in use in cards. */
    uint16_t card_count;

    /** Entries in use in routes. */
    uint16_t route_count;

    /** The cards, in order of bridge ID. */
    mad_state_card cards[MAD_CARDS_MAX];

    /** The inputs that have a route or an align group. */
    mad_state_route routes[MAD_ROUTES_MAX];
} mad_state;

/**
 * One part of a state, as it arrives.
 */
typedef struct mad_state_part {
    /** The version it is part of. */
    mad_state_version version;

    /** When that version applies. */
    mad_shared_time apply_at;

    /** Its number, from 0. */
    uint8_t part;

    /** How many parts there are. */
    uint8_t parts;

    /** Its share of the data, inside the frame that was read. */
    const uint8_t *data;

    /** Bytes in data. */
    size_t size;
} mad_state_part;

/**
 * Where a part of a state is sent.
 */
typedef struct mad_state_envelope {
    /** Who sends it. */
    mad_bridge_id from;

    /** The bridge that asked for it. All zeros sends a STATE message to all
     * bridges instead. */
    mad_bridge_id to;

    /** Which request it replies to. */
    uint16_t request_id;
} mad_state_envelope;

/**
 * The card settings that are sent along with a state.
 */
typedef struct mad_settings_list {
    /** The settings of each card, in the same order as the state's cards, or
     * nullptr for those that are not known. */
    const mad_card_settings *of_card[MAD_CARDS_MAX];
} mad_settings_list;

/**
 * How many parts a state is sent in.
 *
 * @param state The state.
 * @param settings The settings to send with it, or nullptr for none.
 * @return The number of parts, at least 1.
 */
[[nodiscard]] uint8_t mad_state_part_count(const mad_state *state,
                                           const mad_settings_list *settings);

/**
 * Writes a whole Ethernet frame that holds one part of a state.
 *
 * @param state The state.
 * @param settings The settings to send with it, or nullptr for none.
 * @param part The number of the part, from 0.
 * @param envelope Where it is sent.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_state_frame(const mad_state *state,
                             const mad_settings_list *settings, uint8_t part,
                             const mad_state_envelope *envelope,
                             uint8_t *bytes);

/**
 * Writes a whole Ethernet frame that refuses a GET_STATE request.
 *
 * @param envelope Where it is sent.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_no_state_frame(const mad_state_envelope *envelope,
                                uint8_t *bytes);

/**
 * Reads a STATE message, or a GET_STATE reply.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param part Where to put the result, which points into body.
 * @return Whether it is a possible part of a state. Every part except the
 * last has to be full.
 */
[[nodiscard]] bool mad_read_state_part(const uint8_t *body, size_t size,
                                       mad_state_part *part);

/**
 * Whether a system stays within a CAPACITY.
 *
 * @param capacity The CAPACITY.
 * @param bridges How many bridges it has.
 * @param cards How many cards its state lists.
 * @param routes How many routes its state holds.
 * @return Whether it does.
 */
[[nodiscard]] bool mad_capacity_allows(uint8_t capacity, size_t bridges,
                                       size_t cards, size_t routes);

/**
 * Whether a part could belong to a state that stays within a CAPACITY. Only
 * the first part says for certain how large the state is.
 *
 * @param part The part, from mad_read_state_part().
 * @param capacity The CAPACITY, up to MAD_CAPACITY.
 * @return Whether it could.
 */
[[nodiscard]] bool mad_state_part_fits(const mad_state_part *part,
                                       uint8_t capacity);

/**
 * Reads a state from the data of all its parts, joined in order.
 *
 * @param data The data.
 * @param size How many bytes it has.
 * @param state Where to put the result. Its version and time are left as
 * they are. Nothing changes if the data cannot be read.
 * @return Whether the data is a state that this library has room for.
 */
[[nodiscard]] bool mad_read_state(const uint8_t *data, size_t size,
                                  mad_state *state);

/**
 * Whether the data of a state says that it is new, without reading the
 * rest.
 *
 * @param data The data of all its parts, joined in order.
 * @param size How many bytes it has.
 * @return Whether the state is new.
 */
[[nodiscard]] bool mad_state_data_is_new(const uint8_t *data, size_t size);

/**
 * Whether the data of a state says that it is chosen, without reading the
 * rest.
 *
 * @param data The data of all its parts, joined in order.
 * @param size How many bytes it has.
 * @return Whether the state is chosen.
 */
[[nodiscard]] bool mad_state_data_is_chosen(const uint8_t *data, size_t size);

/**
 * Whether the data of a state says that it stays within a CAPACITY, without
 * reading the rest.
 *
 * @param data The data of all its parts, joined in order, or of the first.
 * @param size How many bytes it has.
 * @param capacity The CAPACITY.
 * @return Whether its cards and routes do.
 */
[[nodiscard]] bool mad_state_data_fits(const uint8_t *data, size_t size,
                                       uint8_t capacity);

/**
 * Reads one card entry from the data of a state, without reading the rest.
 *
 * @param data The data of all its parts, joined in order.
 * @param size How many bytes it has.
 * @param index Which entry, from 0.
 * @param card Where to put the card.
 * @return Whether there is such an entry.
 */
[[nodiscard]] bool mad_read_state_card(const uint8_t *data, size_t size,
                                       size_t index, mad_state_card *card);

/**
 * Reads one settings entry from the data of a state.
 *
 * @param data The data of all its parts, joined in order.
 * @param size How many bytes it has.
 * @param index Which entry, from 0.
 * @param handle Where to put the handle of the card that they belong to.
 * @param settings Where to put the settings.
 * @return Whether there is such an entry.
 */
[[nodiscard]] bool mad_read_state_settings(const uint8_t *data, size_t size,
                                           size_t index, mad_handle *handle,
                                           mad_card_settings *settings);

/**
 * Looks up the card on a bridge.
 *
 * @param state The state.
 * @param bridge The bridge.
 * @return The card's entry, or nullptr if the bridge has none.
 */
[[nodiscard]] const mad_state_card *mad_state_find_card(const mad_state *state,
                                                        mad_bridge_id bridge);

/**
 * Looks up a card by its handle.
 *
 * @param state The state.
 * @param handle The handle.
 * @return The card's entry, or nullptr if no card has it.
 */
[[nodiscard]] const mad_state_card *
mad_state_find_handle(const mad_state *state, mad_handle handle);

/**
 * Looks up an input.
 *
 * @param state The state.
 * @param dest The card that receives.
 * @param input Its input.
 * @return The input's entry, or nullptr if it has no route and no align group.
 */
[[nodiscard]] const mad_state_route *
mad_state_find_route(const mad_state *state, mad_handle dest, uint16_t input);

/**
 * Whether two card entries say the same.
 *
 * @param a The first entry.
 * @param b The second entry.
 * @return Whether they are equal.
 */
[[nodiscard]] bool mad_state_card_equal(const mad_state_card *a,
                                        const mad_state_card *b);

#ifdef __cplusplus
}
#endif
