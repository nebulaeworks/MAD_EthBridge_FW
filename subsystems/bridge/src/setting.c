#include "internal.h"

/**
 * Puts together what the setup has to know about the bridge.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param own What the bridge says about its own card, or nullptr if the setup
 * does not need to look at it.
 * @return That.
 */
static mad_setup_world make_world(mad_bridge *bridge, mad_instant now,
                                  const mad_bridge_message *own) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    return (mad_setup_world){
        .current = &bridge->store.current,
        .peers = &bridge->peers,
        .commands = &bridge->commands,
        .memory = &bridge->memory,
        .memory_world = mad_bridge_memory_world(bridge),
        .queue = &coordinator->queue,
        .card = &bridge->card,
        .own = own,
        .follows = mad_follower_follows(&bridge->coordination.follower),
        .capacity = mad_places_capacity(&coordinator->places),
        .link_up = bridge->link_up,
        .next_waiting = bridge->store.next_waiting,
        .now = now};
}

/**
 *
 */
void mad_bridge_add_routes(mad_bridge *bridge, mad_state *state) {
    const mad_setup_world world = make_world(bridge, (mad_instant){}, nullptr);
    mad_setup_add_routes(&bridge->coordination.coordinator.setup, &world,
                         state);
}

/**
 *
 */
void mad_bridge_write_cards(mad_bridge *bridge, mad_instant now) {
    const mad_bridge_message own = mad_bridge_describe(bridge);
    const mad_setup_world world = make_world(bridge, now, &own);
    mad_setup_write_cards(&bridge->coordination.coordinator.setup, &world);
}

/**
 *
 */
void mad_bridge_poll_setup(mad_bridge *bridge, mad_instant now) {
    const mad_setup_world world = make_world(bridge, now, nullptr);
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    if (mad_setup_poll(&coordinator->setup, &world)) {
        coordinator->review_due = now;
    }
}
