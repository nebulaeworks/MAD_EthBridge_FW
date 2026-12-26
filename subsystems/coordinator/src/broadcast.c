#include "broadcast.h"

#include "base/time_units.h"

/** How often the coordinator announces itself. */
static constexpr uint64_t ANNOUNCE_INTERVAL = 250 * MAD_MS;

/** How many times each change is sent. */
static constexpr uint8_t ROUNDS = 3;

/** Time between the starts of two rounds. The last one ends well before the
 * change applies, even if the state is as large as it can be. */
static constexpr uint64_t ROUND_INTERVAL = 60 * MAD_MS;

/** Time between the parts of a message. */
static constexpr uint64_t PART_INTERVAL = 1 * MAD_MS;

/**
 *
 */
void mad_broadcast_begin(mad_broadcast *broadcast, mad_instant now,
                         bool link_up) {
    broadcast->rounds = link_up ? ROUNDS : 0;
    broadcast->part = 0;
    broadcast->part_due = now;
    broadcast->round_began = now;
}

/**
 *
 */
void mad_broadcast_stop(mad_broadcast *broadcast) { broadcast->rounds = 0; }

/**
 *
 */
void mad_broadcast_change_link(mad_broadcast *broadcast, bool link_up,
                               mad_instant first) {
    broadcast->has_announced = false;
    if (link_up) {
        broadcast->announce_due = first;
    } else {
        broadcast->announce_due.ns = MAD_NEVER;
        broadcast->rounds = 0;
    }
}

/**
 *
 */
bool mad_broadcast_is_announcing(const mad_broadcast *broadcast,
                                 mad_instant now) {
    return mad_instant_reached(broadcast->announce_due, now);
}

/**
 *
 */
void mad_broadcast_announce(mad_broadcast *broadcast, mad_instant now,
                            const mad_coordinator_message *message,
                            mad_action *action) {
    while (mad_instant_reached(broadcast->announce_due, now)) {
        broadcast->announce_due =
            mad_instant_after(broadcast->announce_due, ANNOUNCE_INTERVAL);
    }
    broadcast->announced = *message;
    broadcast->has_announced = true;
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size =
        mad_write_coordinator_frame(&broadcast->announced, action->frame);
}

/**
 *
 */
bool mad_broadcast_send_state(mad_broadcast *broadcast, mad_instant now,
                              const mad_state *state, mad_bridge_id from,
                              mad_action *action) {
    if (broadcast->rounds == 0 ||
        !mad_instant_reached(broadcast->part_due, now)) {
        return false;
    }
    const mad_state_envelope envelope = {.from = from};
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size = mad_write_state_frame(state, nullptr, broadcast->part,
                                               &envelope, action->frame);
    broadcast->part_due = mad_instant_after(now, PART_INTERVAL);
    if (++broadcast->part == mad_state_part_count(state, nullptr)) {
        --broadcast->rounds;
        broadcast->part = 0;
        broadcast->round_began =
            mad_instant_after(broadcast->round_began, ROUND_INTERVAL);
        broadcast->part_due = broadcast->round_began;
    }
    return true;
}

/**
 *
 */
const mad_coordinator_message *
mad_broadcast_announced(const mad_broadcast *broadcast) {
    return broadcast->has_announced ? &broadcast->announced : nullptr;
}

/**
 *
 */
mad_instant mad_broadcast_next_poll(const mad_broadcast *broadcast) {
    mad_instant next = broadcast->announce_due;
    if (broadcast->rounds > 0) {
        next = mad_instant_earlier(next, broadcast->part_due);
    }
    return next;
}
