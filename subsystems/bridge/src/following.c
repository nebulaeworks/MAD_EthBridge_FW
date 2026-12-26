#include "internal.h"

/**
 * Puts together what the follower has to know about the bridge.
 *
 * @param bridge The bridge.
 * @return That.
 */
static mad_follower_view make_view(const mad_bridge *bridge) {
    return (mad_follower_view){
        .peers = &bridge->peers,
        .held = mad_store_held(&bridge->store),
        .own = bridge->config.id,
        .is_coordinator = mad_bridge_is_coordinator(bridge),
        .has_to_yield = mad_versions_has_to_yield(bridge),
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
    mad_choice_begin_following(&bridge->coordination.choice);
    mad_memory_begin_to_follow(&bridge->memory, &bridge->peers);
}

/**
 * Does what the follower has decided.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param effects What the follower decided.
 */
static void apply(mad_bridge *bridge, mad_instant now,
                  mad_follower_effects effects) {
    if (effects.stops_coordinator) {
        mad_coordinator_stop(bridge);
    }
    if (effects.cancels_request) {
        mad_bridge_cancel_sync(bridge);
    }
    if (effects.began_following) {
        began_following(bridge);
    }
    if (effects.begins_coordinating) {
        mad_coordinator_begin(bridge, now);
    }
}

/**
 *
 */
void mad_following_start(mad_bridge *bridge, mad_instant now) {
    mad_follower_start(&bridge->coordination.follower, now);
}

/**
 *
 */
void mad_following_hear(mad_bridge *bridge, mad_instant now) {
    mad_follower_hear(&bridge->coordination.follower, now);
}

/**
 *
 */
void mad_following_take_announcement(mad_bridge *bridge, mad_instant now,
                                     const mad_peer *peer) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return;
    }
    mad_coordinator *own = &bridge->coordination.coordinator;
    const mad_coordinator_message announced =
        own->has_announced ? own->announced : mad_coordinator_describe(bridge);
    if (!mad_follower_stays(&announced, &peer->announcement)) {
        mad_coordinator_stop(bridge);
        mad_follower_follow(&bridge->coordination.follower, now, peer->id);
        began_following(bridge);
    } else if (!mad_generation_higher(
                   mad_store_held(&bridge->store)->version.generation,
                   peer->announcement.held.generation)) {
        own->new_generation = true;
    }
}

/**
 *
 */
void mad_following_poll(mad_bridge *bridge, mad_instant now) {
    const mad_follower_view view = make_view(bridge);
    apply(bridge, now,
          mad_follower_poll(&bridge->coordination.follower, &view, now));
}

/**
 *
 */
mad_instant mad_following_next_poll(const mad_bridge *bridge) {
    const mad_follower_view view = make_view(bridge);
    return mad_follower_next_poll(&bridge->coordination.follower, &view);
}
