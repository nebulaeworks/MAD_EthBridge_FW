#include "base/time_units.h"
#include "internal.h"

/** How long a bridge that has just started listens before taking over. */
static constexpr uint64_t START_LISTENING = 2 * MAD_SECOND;

/** Three announcements have been missed after this long: three intervals of
 * 250 ms, and a little for the third to arrive. */
static constexpr uint64_t ANNOUNCEMENT_TIMEOUT = 760 * MAD_MS;

/** How long each bridge has to take over before it is the next one's
 * turn. */
static constexpr uint64_t TURN = 250 * MAD_MS;

/** How long a bridge that has lost its coordinator waits to hear any other
 * before it reports that it is cut off. */
static constexpr uint64_t CUT_OFF_DELAY = 1 * MAD_SECOND;

/**
 * When a peer's last announcement stops counting.
 *
 * @param peer The peer, which must have announced itself.
 * @return That time.
 */
static mad_instant announcement_ends(const mad_peer *peer) {
    return mad_instant_after(peer->announced_at, ANNOUNCEMENT_TIMEOUT);
}

/**
 * Whether a peer's announcements as coordinator are still arriving.
 *
 * @param peer The peer.
 * @param now The current time.
 * @return Whether they are.
 */
static bool is_announcing(const mad_peer *peer, mad_instant now) {
    return mad_peer_counts(peer) && peer->announced_at.ns != MAD_NEVER &&
           !mad_instant_reached(announcement_ends(peer), now);
}

/**
 * Which of two coordinators that meet is to stay.
 *
 * @param a What the first one last announced.
 * @param b What the second one last announced.
 * @return Whether the first one stays.
 */
static bool stays(const mad_coordinator_message *a,
                  const mad_coordinator_message *b) {
    if (a->sender.startup_complete != b->sender.startup_complete) {
        return a->sender.startup_complete;
    }
    if (a->followers != b->followers) {
        return a->followers > b->followers;
    }
    return mad_bridge_id_compare(a->sender.id, b->sender.id) < 0;
}

/**
 * The coordinator to follow, of all those that can be heard.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return The coordinator, or nullptr if there is none.
 */
static const mad_peer *best_coordinator(const mad_bridge *bridge,
                                        mad_instant now) {
    const mad_peer *best = nullptr;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        // One that has stopped says in its BRIDGE messages who it follows.
        if (is_announcing(peer, now) &&
            mad_same_bridge(peer->message.follows, peer->id) &&
            (best == nullptr ||
             stays(&peer->announcement, &best->announcement))) {
            best = peer;
        }
    }
    return best;
}

/**
 * Follows a coordinator.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param id The coordinator.
 */
static void follow(mad_bridge *bridge, mad_instant now, mad_bridge_id id) {
    const mad_bridge_id none = {};
    mad_coordination *coordination = &bridge->coordination;
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_begin_following(&sync);
    coordination->follows = id;
    coordination->follows_since = now;
    coordination->lost = none;
    coordination->cut_off = false;
    mad_choice_begin_following(&coordination->choice);
    mad_memory_begin_to_follow(&bridge->memory, &bridge->peers);
}

/**
 * Stops following a coordinator that has gone.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
static void lose(mad_bridge *bridge, mad_instant now) {
    const mad_bridge_id none = {};
    mad_coordination *coordination = &bridge->coordination;
    mad_bridge_cancel_sync(bridge);
    coordination->lost = coordination->follows;
    coordination->follows = none;
    coordination->lost_at = now;
    coordination->heard_since_loss = false;
    // A bridge that has only just started still listens for its full time.
    if (mad_instant_reached(coordination->turns_from, now)) {
        coordination->turns_from = now;
    }
}

/**
 * Whether a bridge has heard no other since it lost its coordinator, so
 * that it must not take over.
 *
 * @param coordination What the bridge remembers.
 * @return Whether that is so.
 */
static bool is_alone_after_loss(const mad_coordination *coordination) {
    return !mad_bridge_id_is_none(coordination->lost) &&
           !coordination->heard_since_loss;
}

/**
 * When it is a bridge's turn to take over. The lowest bridge ID goes first,
 * leaving out those that are too small.
 *
 * @param bridge The bridge.
 * @return That time, or MAD_NEVER if it is too small itself.
 */
static mad_instant own_turn(const mad_bridge *bridge) {
    const mad_instant never = {MAD_NEVER};
    const mad_coordination *coordination = &bridge->coordination;
    if (mad_bridge_is_too_small(bridge)) {
        return never;
    }
    uint64_t earlier_turns = 0;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (mad_peer_counts(peer) &&
            !mad_same_bridge(peer->id, coordination->lost) &&
            !mad_peer_is_too_small(&bridge->peers,
                                   mad_store_held(&bridge->store), peer) &&
            mad_bridge_id_compare(peer->id, bridge->config.id) < 0) {
            ++earlier_turns;
        }
    }
    return mad_instant_after(coordination->turns_from, earlier_turns * TURN);
}

/**
 *
 */
void mad_follower_start(mad_bridge *bridge, mad_instant now) {
    bridge->coordination.turns_from = mad_instant_after(now, START_LISTENING);
}

/**
 * @internal
 * Bridges that lose the same coordinator hear each other say so within
 * milliseconds. A longer silence means that this bridge was cut off. All of
 * them may have been, for example while a switch restarted, so they first
 * listen for as long as it takes to miss three announcements. Otherwise
 * they would all take over at once.
 */
void mad_follower_hear(mad_bridge *bridge, mad_instant now) {
    const mad_bridge_id none = {};
    mad_coordination *coordination = &bridge->coordination;
    if (!is_alone_after_loss(coordination)) {
        return;
    }
    coordination->heard_since_loss = true;
    if (mad_instant_reached(mad_instant_after(coordination->lost_at, TURN),
                            now)) {
        coordination->lost = none;
        coordination->cut_off = false;
        coordination->turns_from = mad_instant_after(now, ANNOUNCEMENT_TIMEOUT);
    }
}

/**
 *
 */
void mad_follower_take_announcement(mad_bridge *bridge, mad_instant now,
                                    const mad_peer *peer) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return;
    }
    mad_coordinator *own = &bridge->coordination.coordinator;
    const mad_coordinator_message announced =
        own->has_announced ? own->announced : mad_coordinator_describe(bridge);
    if (!stays(&announced, &peer->announcement)) {
        mad_coordinator_stop(bridge);
        follow(bridge, now, peer->id);
    } else if (!mad_generation_higher(
                   mad_store_held(&bridge->store)->version.generation,
                   peer->announcement.held.generation)) {
        own->new_generation = true;
    }
}

/**
 * Stays out of the system for as long as another version runs it.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return Whether one does.
 */
static bool yield(mad_bridge *bridge, mad_instant now) {
    const mad_bridge_id none = {};
    mad_coordination *coordination = &bridge->coordination;
    const bool did_yield = coordination->yields;
    coordination->yields = mad_versions_has_to_yield(bridge);
    if (!coordination->yields) {
        if (did_yield && mad_instant_reached(coordination->turns_from, now)) {
            coordination->turns_from = now;
        }
        return false;
    }
    if (mad_bridge_is_coordinator(bridge)) {
        mad_coordinator_stop(bridge);
    } else if (!mad_bridge_id_is_none(coordination->follows)) {
        mad_bridge_cancel_sync(bridge);
        coordination->follows = none;
    }
    coordination->lost = none;
    coordination->cut_off = false;
    return true;
}

/**
 *
 */
void mad_follower_poll(mad_bridge *bridge, mad_instant now) {
    mad_coordination *coordination = &bridge->coordination;
    if (yield(bridge, now) || mad_bridge_is_coordinator(bridge)) {
        return;
    }

    const mad_peer *best = best_coordinator(bridge, now);
    if (!mad_bridge_id_is_none(coordination->follows)) {
        const mad_peer *followed =
            mad_peers_get(&bridge->peers, coordination->follows);
        const bool audible =
            followed != nullptr && is_announcing(followed, now);
        const bool stopped =
            audible &&
            !mad_same_bridge(followed->message.follows, followed->id);
        if (audible && !(stopped && best != nullptr)) {
            return;
        }
        lose(bridge, now);
    }

    if (best != nullptr) {
        follow(bridge, now, best->id);
    } else if (is_alone_after_loss(coordination)) {
        if (mad_instant_reached(
                mad_instant_after(coordination->lost_at, CUT_OFF_DELAY), now)) {
            coordination->cut_off = true;
        }
    } else if (mad_instant_reached(own_turn(bridge), now)) {
        const mad_bridge_id none = {};
        coordination->lost = none;
        coordination->cut_off = false;
        mad_coordinator_begin(bridge, now);
    }
}

/**
 *
 */
mad_instant mad_follower_next_poll(const mad_bridge *bridge) {
    const mad_instant never = {MAD_NEVER};
    const mad_coordination *coordination = &bridge->coordination;
    if (coordination->yields || mad_bridge_is_coordinator(bridge)) {
        return never;
    }
    if (!mad_bridge_id_is_none(coordination->follows)) {
        const mad_peer *followed =
            mad_peers_get(&bridge->peers, coordination->follows);
        return followed != nullptr ? announcement_ends(followed) : never;
    }
    if (is_alone_after_loss(coordination)) {
        return coordination->cut_off
                   ? never
                   : mad_instant_after(coordination->lost_at, CUT_OFF_DELAY);
    }
    return own_turn(bridge);
}
