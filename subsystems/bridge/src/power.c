#include "base/time_units.h"
#include "contract/host_registers.h"
#include "internal.h"

/** How long to wait before asking the coordinator again to turn the system
 * on. */
static constexpr uint64_t ASK_INTERVAL = 500 * MAD_MS;

/**
 * Whether a state says that the system is off.
 *
 * @param state The state.
 * @return Whether it does. Not if there is no state yet.
 */
static bool is_off(const mad_state *state) {
    return !mad_state_version_is_none(state->version) && !state->on;
}

/**
 * Whether the bridge has to ask another one to turn the system on.
 *
 * @param bridge The bridge.
 * @return Whether it has.
 */
static bool has_to_ask(const mad_bridge *bridge) {
    return bridge->power.turns_on && is_off(&bridge->store.current) &&
           !mad_bridge_id_is_none(
               mad_follower_follows(&bridge->coordination.follower)) &&
           !mad_bridge_is_coordinator(bridge) &&
           !mad_requests_is_active(&bridge->requests, MAD_USER_POWER);
}

/**
 * @internal
 * The reply only says that the coordinator has understood. If it is lost before
 * it has turned the system on, the next one is asked.
 */
void mad_power_poll(mad_bridge *bridge, mad_instant now) {
    if (bridge->power.turns_on && is_off(&bridge->store.current) &&
        mad_bridge_is_coordinator(bridge)) {
        mad_coordinator_ask_power_on(&bridge->coordination.coordinator);
    }
    if (has_to_ask(bridge) && mad_instant_reached(bridge->power.ask_due, now)) {
        const mad_command command = {.target = {MAD_HOST_HANDLE},
                                     .address = MAD_HOST_REG_POWER_ON,
                                     .opcode = MAD_OPCODE_WRITE,
                                     .count = 1,
                                     .values = {1}};
        bridge->power.ask_due = mad_instant_after(now, ASK_INTERVAL);
        mad_requests_ask(&bridge->requests, now, MAD_USER_POWER,
                         mad_follower_follows(&bridge->coordination.follower),
                         &command);
    }
}

/**
 *
 */
mad_instant mad_power_next_poll(const mad_bridge *bridge) {
    const mad_instant never = {MAD_NEVER};
    return has_to_ask(bridge) ? bridge->power.ask_due : never;
}

/**
 * @internal
 * A bridge whose power has just been connected turns the system on. While
 * bridges compete to be the coordinator, one that is on can still lose to one
 * that is off, so this only ends once startup is complete. If the same
 * coordinator turns the system off before that, somebody wants it off.
 */
void mad_power_apply_state(mad_bridge *bridge, mad_instant now) {
    const mad_state *current = &bridge->store.current;
    const mad_state_version before = current->version;
    const bool was_off = is_off(current);
    const bool was_on = current->on;
    mad_store_apply(&bridge->store);
    if (was_off && current->on) {
        mad_memory_forget(&bridge->memory);
        mad_streams_forget(&bridge->streams);
        mad_card_start_again(&bridge->card, now);
    }
    const bool is_started =
        current->on && (current->host_status & MAD_HOST_STARTUP_COMPLETE) != 0;
    const bool is_turned_off =
        was_on && !current->on &&
        before.generation == current->version.generation &&
        mad_bridge_id_compare(before.coordinator,
                              current->version.coordinator) == 0;
    if (is_started || is_turned_off) {
        bridge->power.turns_on = false;
    }
}
