#include "internal.h"

/**
 * Whether a bridge can change the shared state now, as its coordinator.
 *
 * @param bridge The bridge.
 * @return Whether it can.
 */
static bool changes_are_possible(const mad_bridge *bridge) {
    const mad_coordination *coordination = &bridge->coordination;
    return mad_bridge_is_coordinator(bridge) &&
           !mad_sync_is_asking(&coordination->sync) &&
           !mad_choice_is_adopting(&coordination->choice) &&
           !mad_state_version_is_none(mad_store_held(&bridge->store)->version);
}

/**
 *
 */
mad_result mad_bridge_write_card(mad_bridge *bridge, mad_instant now,
                                 const mad_state_card *entry,
                                 const mad_command *command) {
    if (!changes_are_possible(bridge) || !entry->present) {
        return MAD_RESULT_NO_ANSWER;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    const mad_state *held = mad_store_held(&bridge->store);
    const mad_card_change change = mad_changes_for_card(
        &coordinator->queue, held,
        mad_bridge_find_settings(bridge, entry->bridge, entry->card.id), entry,
        command);
    if (change.result != MAD_RESULT_SUCCESS) {
        return change.result;
    }
    if (change.is_changed && held->defaults_apply) {
        mad_changes_end_defaults(mad_store_draft(&bridge->store));
    }
    coordinator->review_due = now;
    return MAD_RESULT_SUCCESS;
}

/**
 * Carries out what a write to the host asks of the coordinator.
 *
 * @param coordinator The coordinator's work.
 * @param change What the write did.
 */
static void follow_host_change(mad_coordinator *coordinator,
                               const mad_host_change *change) {
    mad_rate_ask(&coordinator->rate, change->has_rate);
    if (change->asks_power_on) {
        coordinator->power_on_due = true;
    }
    if (change->asks_power_off) {
        coordinator->power_on_due = false;
    }
}

/**
 *
 */
mad_result mad_bridge_write_host(mad_bridge *bridge, mad_instant now,
                                 const mad_command *command) {
    if (!changes_are_possible(bridge)) {
        return MAD_RESULT_NO_ANSWER;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    mad_store *store = &bridge->store;
    const bool had_draft = store->has_draft;
    const mad_host_change change = mad_changes_for_host(
        mad_store_draft(store), mad_places_capacity(&coordinator->places),
        command);
    if (!change.is_refused) {
        follow_host_change(coordinator, &change);
    }
    if (change.is_changed || coordinator->power_on_due) {
        coordinator->review_due = now;
    }
    if (!change.is_changed && !had_draft) {
        mad_store_drop_draft(store);
    }
    return change.is_refused ? MAD_RESULT_REFUSED : MAD_RESULT_SUCCESS;
}
