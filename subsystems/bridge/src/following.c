#include "internal.h"

/**
 * Puts together what the election has to know about the bridge.
 *
 * @param bridge The bridge.
 * @return That.
 */
static mad_election_view make_view(const mad_bridge *bridge) {
    return (mad_election_view){
        .peers = &bridge->peers,
        .held = mad_store_held(&bridge->store),
        .sender = mad_bridge_sender(bridge),
        .is_coordinator = mad_bridge_is_coordinator(bridge),
        .is_too_small = mad_bridge_is_too_small_alone(bridge)};
}

/**
 * Notes that the bridge follows a new coordinator, in the parts that have to
 * start again for it.
 *
 * @param bridge The bridge.
 */
static void began_following(mad_bridge *bridge) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_begin_following(&sync);
    mad_remembered_settings_begin_to_follow(&bridge->remembered_settings);
}

/**
 * Does what the election has decided.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param effects What the election decided.
 */
static void apply(mad_bridge *bridge, mad_instant now,
                  mad_election_effects effects) {
    if (effects.stops_coordinator) {
        mad_bridge_coordinator_stop(bridge);
    }
    if (effects.cancels_request) {
        mad_bridge_cancel_sync(bridge);
    }
    if (effects.began_following) {
        began_following(bridge);
    }
    if (effects.begins_coordinating) {
        mad_bridge_coordinator_begin(bridge, now);
    }
}

/**
 *
 */
void mad_following_start(mad_bridge *bridge, mad_instant now) {
    mad_election_start(&bridge->election, now);
}

/**
 *
 */
void mad_following_hear(mad_bridge *bridge, mad_instant now) {
    mad_election_hear(&bridge->election, now);
}

/**
 *
 */
void mad_following_take_announcement(mad_bridge *bridge, mad_instant now,
                                     const mad_peer *peer) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return;
    }
    const mad_coordinator_message announced =
        mad_bridge_coordinator_announcement(bridge);
    if (!mad_election_stays(&announced, &peer->announcement)) {
        mad_bridge_coordinator_stop(bridge);
        mad_election_follow(&bridge->election, now, peer->id);
        began_following(bridge);
    } else if (!mad_generation_higher(
                   mad_store_held(&bridge->store)->version.generation,
                   peer->announcement.held.generation)) {
        mad_coordinator_ask_new_generation(&bridge->coordinator);
    }
}

/**
 *
 */
void mad_following_poll(mad_bridge *bridge, mad_instant now) {
    const mad_election_view view = make_view(bridge);
    apply(bridge, now, mad_election_poll(&bridge->election, &view, now));
}

/**
 *
 */
mad_instant mad_following_next_poll(const mad_bridge *bridge) {
    const mad_election_view view = make_view(bridge);
    return mad_election_next_poll(&bridge->election, &view);
}
