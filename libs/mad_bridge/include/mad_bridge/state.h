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

/** Cards that a state can list, including absent ones. */
constexpr size_t MAD_CARDS_MAX = 64;

/** Routes that a state can hold. Enough for 16 cards with 15 inputs. */
constexpr size_t MAD_ROUTES_MAX = 256;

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
    /** Startup is complete. */
    MAD_HOST_STARTUP_COMPLETE = 1 << 5,

    /** The bridge is cut off. Never set in the shared state, because each
     * bridge has its own. */
    MAD_HOST_CUT_OFF = 1 << 6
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
 * How many parts a state is sent in.
 *
 * @param state The state.
 * @return The number of parts, at least 1.
 */
[[nodiscard]] uint8_t mad_state_part_count(const mad_state *state);

/**
 * Writes a whole Ethernet frame that holds one part of a state.
 *
 * @param state The state.
 * @param part The number of the part, from 0.
 * @param envelope Where it is sent.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_state_frame(const mad_state *state, uint8_t part,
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
 * Looks up the card on a bridge.
 *
 * @param state The state.
 * @param bridge The bridge.
 * @return The card's entry, or nullptr if the bridge has none.
 */
[[nodiscard]] const mad_state_card *mad_state_find_card(const mad_state *state,
                                                        mad_bridge_id bridge);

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
