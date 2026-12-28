#include "follower/follower.h"

#include "base/time_units.h"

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
    return mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
           peer->announced_at.ns != MAD_NEVER &&
           !mad_instant_reached(announcement_ends(peer), now);
}

/**
 *
 */
bool mad_follower_stays(const mad_coordinator_message *a,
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
 * @param peers The peers.
 * @param now The current time.
 * @return The coordinator, or nullptr if there is none.
 */
static const mad_peer *best_coordinator(const mad_peers *peers,
                                        mad_instant now) {
    const mad_peer *best = nullptr;
    for (size_t i = 0; i < peers->count; ++i) {
        const mad_peer *peer = &peers->list[i];
        // One that has stopped says in its BRIDGE messages who it follows.
        if (is_announcing(peer, now) &&
            mad_same_bridge(peer->message.follows, peer->id) &&
            (best == nullptr ||
             mad_follower_stays(&peer->announcement, &best->announcement))) {
            best = peer;
        }
    }
    return best;
}

/**
 *
 */
void mad_follower_follow(mad_follower *follower, mad_instant now,
                         mad_bridge_id id) {
    const mad_bridge_id none = {};
    follower->follows = id;
    follower->follows_since = now;
    follower->lost = none;
    follower->cut_off = false;
}

/**
 *
 */
void mad_follower_coordinate(mad_follower *follower, mad_bridge_id own) {
    follower->follows = own;
}

/**
 *
 */
void mad_follower_stop(mad_follower *follower) {
    const mad_bridge_id none = {};
    follower->follows = none;
}

/**
 * Stops following a coordinator that has gone.
 *
 * @param follower The follower.
 * @param now The current time.
 */
static void lose(mad_follower *follower, mad_instant now) {
    const mad_bridge_id none = {};
    follower->lost = follower->follows;
    follower->follows = none;
    follower->lost_at = now;
    follower->heard_since_loss = false;
    // A bridge that has only just started still listens for its full time.
    if (mad_instant_reached(follower->turns_from, now)) {
        follower->turns_from = now;
    }
}

/**
 * Whether a bridge has heard no other since it lost its coordinator, so
 * that it must not take over.
 *
 * @param follower The follower.
 * @return Whether that is so.
 */
static bool is_alone_after_loss(const mad_follower *follower) {
    return !mad_bridge_id_is_none(follower->lost) &&
           !follower->heard_since_loss;
}

/**
 * When it is a bridge's turn to take over. The lowest bridge ID goes first,
 * leaving out those that are too small.
 *
 * @param follower The follower.
 * @param view What it has to know about the bridge.
 * @return That time, or MAD_NEVER if it is too small itself.
 */
static mad_instant own_turn(const mad_follower *follower,
                            const mad_follower_view *view) {
    const mad_instant never = {MAD_NEVER};
    if (view->is_too_small) {
        return never;
    }
    uint64_t earlier_turns = 0;
    for (size_t i = 0; i < view->peers->count; ++i) {
        const mad_peer *peer = &view->peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            !mad_same_bridge(peer->id, follower->lost) &&
            !mad_peer_is_too_small(view->peers, view->held, peer) &&
            mad_bridge_id_compare(peer->id, view->own) < 0) {
            ++earlier_turns;
        }
    }
    return mad_instant_after(follower->turns_from, earlier_turns * TURN);
}

/**
 *
 */
void mad_follower_start(mad_follower *follower, mad_instant now) {
    follower->turns_from = mad_instant_after(now, START_LISTENING);
}

/**
 * @internal
 * Bridges that lose the same coordinator hear each other say so within
 * milliseconds. A longer silence means that this bridge was cut off. All of
 * them may have been, for example while a switch restarted, so they first
 * listen for as long as it takes to miss three announcements. Otherwise
 * they would all take over at once.
 */
void mad_follower_hear(mad_follower *follower, mad_instant now) {
    const mad_bridge_id none = {};
    if (!is_alone_after_loss(follower)) {
        return;
    }
    follower->heard_since_loss = true;
    if (mad_instant_reached(mad_instant_after(follower->lost_at, TURN), now)) {
        follower->lost = none;
        follower->cut_off = false;
        follower->turns_from = mad_instant_after(now, ANNOUNCEMENT_TIMEOUT);
    }
}

/**
 * Stays out of the system for as long as another version runs it.
 *
 * @param follower The follower.
 * @param view What it has to know about the bridge.
 * @param now The current time.
 * @param effects What the bridge has to do, which this adds to.
 * @return Whether it does.
 */
static bool yield(mad_follower *follower, const mad_follower_view *view,
                  mad_instant now, mad_follower_effects *effects) {
    const mad_bridge_id none = {};
    const bool did_yield = follower->yields;
    follower->yields = view->has_to_yield;
    if (!follower->yields) {
        if (did_yield && mad_instant_reached(follower->turns_from, now)) {
            follower->turns_from = now;
        }
        return false;
    }
    if (view->is_coordinator) {
        effects->stops_coordinator = true;
    } else if (!mad_bridge_id_is_none(follower->follows)) {
        effects->cancels_request = true;
        follower->follows = none;
    }
    follower->lost = none;
    follower->cut_off = false;
    return true;
}

/**
 * Whether a bridge goes on following its coordinator.
 *
 * @param follower The follower.
 * @param peers The peers.
 * @param best The coordinator that is best to follow, or nullptr.
 * @param now The current time.
 * @return Whether it does.
 */
static bool keeps_following(const mad_follower *follower,
                            const mad_peers *peers, const mad_peer *best,
                            mad_instant now) {
    const mad_peer *followed = mad_peers_get(peers, follower->follows);
    const bool audible = followed != nullptr && is_announcing(followed, now);
    const bool stopped =
        audible && !mad_same_bridge(followed->message.follows, followed->id);
    return audible && !(stopped && best != nullptr);
}

/**
 * What a bridge does while it follows nobody, and nobody can be heard.
 *
 * @param follower The follower.
 * @param view What it has to know about the bridge.
 * @param now The current time.
 * @param effects What the bridge has to do, which this adds to.
 */
static void wait_for_turn(mad_follower *follower, const mad_follower_view *view,
                          mad_instant now, mad_follower_effects *effects) {
    const mad_bridge_id none = {};
    if (is_alone_after_loss(follower)) {
        if (mad_instant_reached(
                mad_instant_after(follower->lost_at, CUT_OFF_DELAY), now)) {
            follower->cut_off = true;
        }
    } else if (mad_instant_reached(own_turn(follower, view), now)) {
        follower->lost = none;
        follower->cut_off = false;
        effects->begins_coordinating = true;
    }
}

/**
 *
 */
mad_follower_effects mad_follower_poll(mad_follower *follower,
                                       const mad_follower_view *view,
                                       mad_instant now) {
    mad_follower_effects effects = {};
    if (yield(follower, view, now, &effects) || view->is_coordinator) {
        return effects;
    }
    const mad_peer *best = best_coordinator(view->peers, now);
    if (!mad_bridge_id_is_none(follower->follows)) {
        if (keeps_following(follower, view->peers, best, now)) {
            return effects;
        }
        lose(follower, now);
        effects.cancels_request = true;
    }
    if (best != nullptr) {
        mad_follower_follow(follower, now, best->id);
        effects.began_following = true;
    } else {
        wait_for_turn(follower, view, now, &effects);
    }
    return effects;
}

/**
 *
 */
mad_instant mad_follower_next_poll(const mad_follower *follower,
                                   const mad_follower_view *view) {
    const mad_instant never = {MAD_NEVER};
    if (follower->yields || view->is_coordinator) {
        return never;
    }
    if (!mad_bridge_id_is_none(follower->follows)) {
        const mad_peer *followed =
            mad_peers_get(view->peers, follower->follows);
        return followed != nullptr ? announcement_ends(followed) : never;
    }
    if (is_alone_after_loss(follower)) {
        return follower->cut_off
                   ? never
                   : mad_instant_after(follower->lost_at, CUT_OFF_DELAY);
    }
    return own_turn(follower, view);
}

/**
 *
 */
mad_bridge_id mad_follower_follows(const mad_follower *follower) {
    return follower->follows;
}

/**
 *
 */
mad_instant mad_follower_since(const mad_follower *follower) {
    return follower->follows_since;
}

/**
 *
 */
bool mad_follower_is_cut_off(const mad_follower *follower) {
    return follower->cut_off;
}

/**
 *
 */
bool mad_follower_yields(const mad_follower *follower) {
    return follower->yields;
}
