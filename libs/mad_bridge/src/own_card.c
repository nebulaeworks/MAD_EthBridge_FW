#include "internal.h"

/**
 * Whether a state lists the bridge's own card, as it is now.
 *
 * @param bridge The bridge.
 * @param state The state.
 * @return Whether it does.
 */
static bool is_listed(const mad_bridge *bridge, const mad_state *state) {
    const mad_state_card *entry = mad_state_find_card(state, bridge->config.id);
    const mad_card_identity *own = &bridge->card.identity;
    return own->contract != 0 && entry != nullptr && entry->card.id == own->id;
}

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
               !coordination->coordinator.adopting &&
               !coordination->request.active;
    }
    return coordination->looked_up &&
           coordination->looked_up_card == bridge->card.identity.id;
}

/**
 *
 */
void mad_own_card_poll(mad_bridge *bridge) {
    const mad_bridge_id id = bridge->config.id;
    const mad_state *held = mad_store_held(&bridge->store);
    mad_card *card = &bridge->card;
    if (is_listed(bridge, held) && mad_card_needs_settings(card) &&
        has_looked_up(bridge)) {
        mad_setup_match_memory(bridge);
        mad_card_restore(card, mad_memory_find(bridge, id, card->identity.id));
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
        .audible = current->on && !bridge->coordination.yields &&
                   is_listed(bridge, current) &&
                   (current->host_status & MAD_HOST_RATE_CHANGING) == 0 &&
                   !mad_bridge_is_too_small(bridge)};
    mad_card_set_orders(&bridge->card, &orders);
}
