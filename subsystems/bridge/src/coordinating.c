#include "internal.h"

/**
 * Whether a card has an input that has not received its stream for so long
 * that this is a fault.
 *
 * @param context The bridge.
 * @param state The state that lists the card.
 * @param card The card.
 * @return Whether it has.
 */
static bool has_fault(void *context, const mad_state *state,
                      const mad_state_card *card) {
    return mad_reports_has_fault(context, state, card);
}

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
    mad_coordination *coordination = &bridge->coordination;
    return (mad_coordinator_world){
        .store = &bridge->store,
        .peers = &bridge->peers,
        .commands = &bridge->commands,
        .memory = &bridge->memory,
        .memory_world = mad_bridge_memory_world(bridge),
        .card = &bridge->card,
        .clock = &bridge->clock,
        .own = own,
        .follows = mad_follower_follows(&coordination->follower),
        .highest_generation = &coordination->highest_generation,
        .session = coordination->session,
        .last_arrival = &coordination->last_arrival,
        .check = {.has_fault = has_fault, .context = bridge},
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
    mad_coordination *coordination = &bridge->coordination;
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_begin_as_coordinator(&sync);
    mad_follower_coordinate(&coordination->follower, bridge->config.id);
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    mad_coordinator_begin(&coordination->coordinator, &world,
                          first_announcement(bridge, now));
}

/**
 *
 */
void mad_bridge_coordinator_stop(mad_bridge *bridge) {
    mad_coordination *coordination = &bridge->coordination;
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_cancel(&sync);
    const mad_coordinator_world world =
        make_world(bridge, (mad_instant){}, nullptr);
    mad_coordinator_stop(&coordination->coordinator, &world);
    mad_follower_stop(&coordination->follower);
}

/**
 *
 */
void mad_bridge_coordinator_change_link(mad_bridge *bridge, mad_instant now) {
    mad_coordinator_change_link(&bridge->coordination.coordinator,
                                bridge->link_up,
                                first_announcement(bridge, now));
}

/**
 *
 */
void mad_bridge_coordinator_adopted(mad_bridge *bridge, mad_instant now,
                                    mad_bridge_id target, bool received) {
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    mad_coordinator_adopted(&bridge->coordination.coordinator, &world, target,
                            received);
}

/**
 *
 */
void mad_bridge_coordinator_poll(mad_bridge *bridge, mad_instant now) {
    mad_coordination *coordination = &bridge->coordination;
    const mad_sync_status status =
        mad_sync_get_status(&coordination->sync, &bridge->store);
    if (!mad_bridge_is_coordinator(bridge) || status.is_asking ||
        !mad_coordinator_begin_review(&coordination->coordinator, now)) {
        return;
    }
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    if (mad_sync_review(&sync, now)) {
        return;
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world = make_world(bridge, now, &own);
    mad_coordinator_review(&coordination->coordinator, &world);
}

/**
 *
 */
bool mad_bridge_coordinator_send(mad_bridge *bridge, mad_instant now,
                                 mad_action *action) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return false;
    }
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world = make_world(bridge, now, &own);
    return mad_coordinator_send(&bridge->coordination.coordinator, &world,
                                action);
}

/**
 *
 */
mad_coordinator_message
mad_bridge_coordinator_announcement(mad_bridge *bridge) {
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_coordinator_world world =
        make_world(bridge, (mad_instant){}, &own);
    return mad_coordinator_announcement(&bridge->coordination.coordinator,
                                        &world);
}

/**
 *
 */
mad_instant mad_bridge_coordinator_next_poll(const mad_bridge *bridge) {
    if (!mad_bridge_is_coordinator(bridge)) {
        return (mad_instant){MAD_NEVER};
    }
    return mad_coordinator_next_poll(
        &bridge->coordination.coordinator,
        !mad_sync_get_status(&bridge->coordination.sync, &bridge->store)
             .is_asking);
}

/**
 *
 */
void mad_bridge_poll_setup(mad_bridge *bridge, mad_instant now) {
    const mad_coordinator_world world = make_world(bridge, now, nullptr);
    mad_coordinator_poll_setup(&bridge->coordination.coordinator, &world);
}

/**
 * Whether a bridge can change the shared state now, as its coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it can.
 */
static bool changes_are_possible(const mad_bridge *bridge) {
    const mad_sync_status status =
        mad_sync_get_status(&bridge->coordination.sync, &bridge->store);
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
    return mad_coordinator_write_card(&bridge->coordination.coordinator, &world,
                                      entry, command);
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
    return mad_coordinator_write_host(&bridge->coordination.coordinator, &world,
                                      command);
}
