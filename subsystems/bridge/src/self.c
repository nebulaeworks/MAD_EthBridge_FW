#include "base/time_units.h"
#include "internal.h"

/** Messages caused by the same event are spread over this long. */
static constexpr uint64_t EVENT_SPREAD = 10 * MAD_MS;

/**
 *
 */
mad_sender mad_bridge_sender(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    mad_sender sender = {};
    sender.id = bridge->config.id;
    sender.has_card = bridge->card.phase != MAD_CARD_ABSENT;
    sender.startup_complete =
        (held->host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
    sender.state_is_new = held->is_new;
    sender.state_is_chosen = held->is_chosen;
    return sender;
}

/**
 *
 */
mad_bridge_message mad_bridge_describe(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    mad_bridge_message message = {};
    message.sender = mad_bridge_sender(bridge);
    message.follows = mad_election_follows(&bridge->election);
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
mad_instant mad_bridge_soon(mad_bridge *bridge, mad_instant now) {
    return mad_instant_after(now,
                             mad_random_below(&bridge->random, EVENT_SPREAD));
}

/**
 *
 */
bool mad_bridge_is_coordinator(const mad_bridge *bridge) {
    return mad_same_bridge(mad_election_follows(&bridge->election),
                           bridge->config.id);
}

/**
 *
 */
mad_bridge_view mad_bridge_get_view(const mad_bridge *bridge) {
    return (mad_bridge_view){
        .is_coordinator = mad_bridge_is_coordinator(bridge),
        .follows = mad_election_follows(&bridge->election),
        .is_cut_off = mad_election_is_cut_off(&bridge->election),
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
                      (mad_election_is_cut_off(&bridge->election)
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
mad_remembered_settings_world
mad_bridge_remembered_settings_world(const mad_bridge *bridge) {
    return (mad_remembered_settings_world){
        .own = bridge->config.id,
        .card = &bridge->card,
        .held = mad_store_held(&bridge->store),
        .kind = mad_sync_get_status(&bridge->sync, &bridge->store).kind,
        .is_coordinator = mad_bridge_is_coordinator(bridge)};
}

/**
 *
 */
mad_streams_world mad_bridge_streams_world(const mad_bridge *bridge,
                                           mad_instant now) {
    return (mad_streams_world){.store = &bridge->store,
                               .remembered_settings =
                                   &bridge->remembered_settings,
                               .remembered_settings_world =
                                   mad_bridge_remembered_settings_world(bridge),
                               .now = now};
}

/**
 *
 */
mad_controller_world mad_bridge_controller_world(mad_bridge *bridge,
                                                 mad_instant now) {
    return (mad_controller_world){
        .store = &bridge->store,
        .peers = &bridge->peers,
        .remembered_settings = &bridge->remembered_settings,
        .remembered_settings_world =
            mad_bridge_remembered_settings_world(bridge),
        .streams = &bridge->streams,
        .card = &bridge->card,
        .requests = &bridge->requests,
        .abilities = &bridge->config.abilities,
        .firmware_version = bridge->config.firmware_version,
        .host_status = mad_bridge_host_status(bridge),
        .follows = mad_election_follows(&bridge->election),
        .now = now};
}

/**
 *
 */
const mad_card_settings *mad_bridge_find_settings(const mad_bridge *bridge,
                                                  mad_bridge_id id,
                                                  uint16_t card_id) {
    const mad_remembered_settings_world world =
        mad_bridge_remembered_settings_world(bridge);
    return mad_remembered_settings_find(&bridge->remembered_settings, &world,
                                        id, card_id);
}

/**
 *
 */
bool mad_bridge_introduces_itself(const mad_bridge *bridge) {
    return mad_sync_introduces_itself(&bridge->sync, &bridge->store,
                                      &bridge->peers,
                                      mad_election_follows(&bridge->election));
}

/**
 *
 */
mad_sync_context mad_bridge_sync_context(mad_bridge *bridge) {
    return (mad_sync_context){
        .sync = &bridge->sync,
        .store = &bridge->store,
        .peers = &bridge->peers,
        .remembered_settings = &bridge->remembered_settings,
        .requests = &bridge->requests,
        .random = &bridge->random,
        .card = &bridge->card,
        .own = bridge->config.id,
        .capacity = bridge->config.abilities.capacity,
        .follows = mad_election_follows(&bridge->election),
        .follows_since = mad_election_since(&bridge->election),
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
