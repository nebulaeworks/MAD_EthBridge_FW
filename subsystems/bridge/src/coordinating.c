#include "internal.h"

/**
 * Puts together what the coordinator has to know about the bridge.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param own What the bridge says about its own card, or nullptr if the call
 * does not need to look at it.
 * @return That.
 */
static mad_coordinator_world make_world(mad_bridge *bridge, mad_instant now,
                                        const mad_bridge_message *own) {
    return (mad_coordinator_world){
        .store = &bridge->store,
        .peers = &bridge->peers,
        .requests = &bridge->requests,
        .remembered_settings = &bridge->remembered_settings,
        .remembered_settings_world =
            mad_bridge_remembered_settings_world(bridge),
        .card = &bridge->card,
        .clock = &bridge->clock,
        .own = own,
        .follows = mad_election_follows(&bridge->election),
        .streams = &bridge->streams,
        .link_up = bridge->link_up,
        .now = now};
}

/**
 * When to make the first announcement.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @return The time, which is only chosen if the link is up.
 */
static mad_instant first_announcement(mad_bridge *bridge, mad_instant now) {
    return bridge->link_up ? mad_bridge_soon(bridge, now) : (mad_instant){};
}

/**
 *
 */
void mad_bridge_coordinator_begin(mad_bridge *bridge, mad_instant now) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_begin_as_coordinator(&sync);
    mad_election_coordinate(&bridge->election, bridge->config.id);
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    mad_coordinator_begin(&bridge->coordinator, &world,
                          first_announcement(bridge, now));
}

/**
 *
 */
void mad_bridge_coordinator_stop(mad_bridge *bridge) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_cancel(&sync);
    const mad_coordinator_world world =
        make_world(bridge, (mad_instant){}, nullptr);
    mad_coordinator_stop(&bridge->coordinator, &world);
    mad_election_stop(&bridge->election);
}

/**
 *
 */
void mad_bridge_coordinator_change_link(mad_bridge *bridge, mad_instant now) {
    mad_coordinator_change_link(&bridge->coordinator, bridge->link_up,
                                first_announcement(bridge, now));
}

/**
 *
 */
void mad_bridge_coordinator_adopted(mad_bridge *bridge, mad_instant now,
                                    mad_bridge_id target, bool received) {
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    if (mad_coordinator_adopted(&bridge->coordinator, &world, received)) {
        mad_peers_forget_held(&bridge->peers, target);
    }
}

/**
 *
 */
void mad_bridge_coordinator_poll(mad_bridge *bridge, mad_instant now) {
    const mad_sync_status status =
        mad_sync_get_status(&bridge->sync, &bridge->store);
    if (!mad_bridge_is_coordinator(bridge) || status.is_asking ||
        !mad_coordinator_begin_review(&bridge->coordinator, now)) {
        return;
    }
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    if (mad_sync_review(&sync, now)) {
        return;
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world = make_world(bridge, now, &own);
    mad_coordinator_review(&bridge->coordinator, &world);
}

/**
 *
 */
bool mad_bridge_coordinator_send(mad_bridge *bridge, mad_instant now,
                                 mad_frame *frame) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return false;
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world = make_world(bridge, now, &own);
    return mad_coordinator_send(&bridge->coordinator, &world, frame);
}

/**
 *
 */
mad_coordinator_message
mad_bridge_coordinator_announcement(mad_bridge *bridge) {
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world =
        make_world(bridge, (mad_instant){}, &own);
    return mad_coordinator_announcement(&bridge->coordinator, &world);
}

/**
 *
 */
mad_instant mad_bridge_coordinator_next_poll(const mad_bridge *bridge) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return (mad_instant){MAD_NEVER};
    }
    return mad_coordinator_next_poll(
        &bridge->coordinator,
        !mad_sync_get_status(&bridge->sync, &bridge->store).is_asking);
}

/**
 *
 */
void mad_bridge_poll_setup(mad_bridge *bridge, mad_instant now) {
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    mad_coordinator_poll_setup(&bridge->coordinator, &world);
}

/**
 * Whether a bridge can change the shared state now, as its coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it can.
 */
static bool changes_are_possible(const mad_bridge *bridge) {
    const mad_sync_status status =
        mad_sync_get_status(&bridge->sync, &bridge->store);
    return mad_bridge_is_coordinator(bridge) && !status.is_asking &&
           !status.is_adopting &&
           !mad_state_version_is_none(mad_store_held(&bridge->store)->version);
}

/**
 *
 */
mad_result mad_bridge_write_card(mad_bridge *bridge, mad_instant now,
                                 const mad_state_card *entry,
                                 const mad_command *command) {
    if (!changes_are_possible(bridge)) {
        return MAD_RESULT_NO_ANSWER;
    }
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    return mad_coordinator_write_card(&bridge->coordinator, &world, entry,
                                      command);
}

/**
 *
 */
mad_result mad_bridge_write_host(mad_bridge *bridge, mad_instant now,
                                 const mad_command *command) {
    if (!changes_are_possible(bridge)) {
        return MAD_RESULT_NO_ANSWER;
    }
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    return mad_coordinator_write_host(&bridge->coordinator, &world, command);
}
