#include "internal.h"

/**
 * Whether everything that could be known about the card's settings is now
 * remembered, so that a card without any must be new.
 *
 * @internal
 * A coordinator waits until startup is complete. Until then, there may be
 * bridges with an older state that it has not heard yet, for example because
 * its own link is still down.
 *
 * @param bridge The bridge, whose card is listed.
 * @return Whether it is.
 */
static bool has_looked_up(const mad_bridge *bridge) {
    const mad_coordination *coordination = &bridge->coordination;
    if (mad_bridge_is_coordinator(bridge)) {
        return mad_store_is_established(&bridge->store) &&
               !mad_choice_is_adopting(&coordination->choice) &&
               !mad_sync_is_asking(&coordination->sync);
    }
    return mad_sync_looked_up(&coordination->sync, bridge->card.identity.id);
}

/**
 * Whether the card has to be off, as the system is.
 *
 * @param bridge The bridge.
 * @return Whether it has. Not if the bridge is about to turn the system on.
 */
static bool is_off(const mad_bridge *bridge) {
    const mad_state *current = &bridge->store.current;
    return !mad_state_version_is_none(current->version) && !current->on &&
           !bridge->power.turns_on;
}

/**
 *
 */
void mad_own_card_poll(mad_bridge *bridge) {
    const mad_bridge_id id = bridge->config.id;
    const mad_state *held = mad_store_held(&bridge->store);
    mad_card *card = &bridge->card;
    if (mad_own_entry(bridge, held) != nullptr &&
        mad_card_needs_settings(card) && has_looked_up(bridge)) {
        mad_memory_match_defaults(&bridge->memory,
                                  mad_store_held(&bridge->store));
        mad_card_restore(
            card, mad_bridge_find_settings(bridge, id, card->identity.id));
    }
}

/**
 *
 */
void mad_own_card_give_orders(mad_bridge *bridge) {
    const mad_state *current = &bridge->store.current;
    const mad_card_orders orders = {
        .rate = current->rate,
        .bridge_rates = bridge->config.abilities.rates,
        .may_start_clocks = bridge->clock.synchronised,
        .audible = current->on &&
                   !mad_follower_yields(&bridge->coordination.follower) &&
                   mad_own_entry(bridge, current) != nullptr &&
                   (current->host_status & MAD_HOST_RATE_CHANGING) == 0 &&
                   !mad_bridge_is_too_small(bridge),
        .shut_down = is_off(bridge)};
    mad_card_set_orders(&bridge->card, &orders);
}
