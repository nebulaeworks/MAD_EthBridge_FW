#include "base/time_units.h"
#include "internal.h"

/** Messages caused by the same event are spread over this long. */
static constexpr uint64_t EVENT_SPREAD = 10 * MAD_MS;

/**
 *
 */
mad_bridge_message mad_bridge_describe(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    mad_bridge_message message = {};
    message.sender.id = bridge->config.id;
    message.sender.has_card = bridge->card.phase != MAD_CARD_ABSENT;
    message.sender.startup_complete =
        (held->host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
    message.sender.state_is_new = held->is_new;
    message.sender.state_is_chosen = held->is_chosen;
    message.follows = mad_follower_follows(&bridge->coordination.follower);
    message.synchronised = bridge->clock.synchronised;
    if (mad_card_knows_settings(&bridge->card)) {
        message.settings = bridge->card.own.values;
        message.settings_untouched = bridge->card.own.untouched;
    } else {
        // Reset values must not be reported in their place.
        message.settings_lost = message.sender.has_card;
    }
    message.held = held->version;
    message.card = bridge->card.identity;
    message.abilities = bridge->config.abilities;
    message.status = mad_card_status(&bridge->card);
    message.faults = bridge->card.faults;
    message.restarts = bridge->card.restarts;
    return message;
}

/**
 *
 */
const mad_state_card *mad_own_entry(const mad_bridge *bridge,
                                    const mad_state *state) {
    const mad_state_card *entry = mad_state_find_card(state, bridge->config.id);
    const mad_card_identity *own = &bridge->card.identity;
    return own->contract != 0 && entry != nullptr && entry->card.id == own->id
               ? entry
               : nullptr;
}

/**
 *
 */
mad_instant mad_bridge_soon(mad_bridge *bridge, mad_instant now) {
    return mad_instant_after(now,
                             mad_random_below(&bridge->random, EVENT_SPREAD));
}

/**
 *
 */
bool mad_bridge_is_coordinator(const mad_bridge *bridge) {
    return mad_same_bridge(mad_follower_follows(&bridge->coordination.follower),
                           bridge->config.id);
}

/**
 *
 */
mad_bridge_view mad_bridge_get_view(const mad_bridge *bridge) {
    return (mad_bridge_view){
        .is_coordinator = mad_bridge_is_coordinator(bridge),
        .follows = mad_follower_follows(&bridge->coordination.follower),
        .is_cut_off = mad_follower_is_cut_off(&bridge->coordination.follower),
        .is_synchronised = bridge->clock.synchronised,
        .is_state_changing = bridge->store.next_waiting};
}

/**
 *
 */
bool mad_bridge_may_be_clock_master(const mad_bridge *bridge, mad_instant now) {
    return mad_clock_may_be_master(&bridge->clock, now);
}

/**
 *
 */
uint16_t mad_bridge_host_status(const mad_bridge *bridge) {
    return (uint16_t)(bridge->store.current.host_status |
                      (mad_follower_is_cut_off(&bridge->coordination.follower)
                           ? MAD_HOST_CUT_OFF
                           : 0));
}

/**
 *
 */
bool mad_bridge_hears(const mad_bridge *bridge, mad_bridge_id id) {
    const mad_peer *peer = mad_peers_get(&bridge->peers, id);
    return peer != nullptr && peer->present;
}

/**
 *
 */
const mad_bridge_message *mad_bridge_heard_from(const mad_bridge *bridge,
                                                mad_bridge_id id) {
    const mad_peer *peer = mad_peers_get(&bridge->peers, id);
    return peer != nullptr ? &peer->message : nullptr;
}

/**
 *
 */
mad_memory_world mad_bridge_memory_world(const mad_bridge *bridge) {
    return (mad_memory_world){.own = bridge->config.id,
                              .card = &bridge->card,
                              .held = mad_store_held(&bridge->store),
                              .kind = mad_choice_own_kind(&bridge->store),
                              .is_coordinator =
                                  mad_bridge_is_coordinator(bridge)};
}

/**
 *
 */
const mad_card_settings *mad_bridge_find_settings(const mad_bridge *bridge,
                                                  mad_bridge_id id,
                                                  uint16_t card_id) {
    const mad_memory_world world = mad_bridge_memory_world(bridge);
    return mad_memory_find(&bridge->memory, &world, id, card_id);
}

/**
 *
 */
bool mad_bridge_introduces_itself(const mad_bridge *bridge) {
    return mad_choice_introduces_itself(
        &bridge->coordination.choice, &bridge->store, &bridge->peers,
        mad_follower_follows(&bridge->coordination.follower));
}

/**
 *
 */
mad_sync_context mad_bridge_sync_context(mad_bridge *bridge) {
    return (mad_sync_context){
        .sync = &bridge->coordination.sync,
        .store = &bridge->store,
        .peers = &bridge->peers,
        .memory = &bridge->memory,
        .choice = &bridge->coordination.choice,
        .commands = &bridge->commands,
        .random = &bridge->random,
        .card = &bridge->card,
        .own = bridge->config.id,
        .capacity = bridge->config.abilities.capacity,
        .follows = mad_follower_follows(&bridge->coordination.follower),
        .follows_since = mad_follower_since(&bridge->coordination.follower),
        .is_coordinator = mad_bridge_is_coordinator(bridge),
        .link_up = bridge->link_up};
}

/**
 *
 */
void mad_bridge_cancel_sync(mad_bridge *bridge) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_cancel(&sync);
}
