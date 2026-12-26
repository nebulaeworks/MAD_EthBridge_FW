#include "base/registers.h"
#include "base/time_units.h"
#include "internal.h"
#include "rules/defaults.h"

/** How long to leave a card alone after a command to it has failed. */
static constexpr uint64_t RETRY_DELAY = 200 * MAD_MS;

/**
 * Finds a mixer that has just been added and works, and notes that every other
 * new card has been seen.
 *
 * @internal
 * A mixer that is not READY yet is still new once it is.
 *
 * @param state The state, for which the default setup is in charge.
 * @param entry The card's entry, or nullptr if it is not listed.
 * @param is_newcomer Whether the card is new. Cleared once it has been seen.
 * @param found The mixer with the lowest handle so far, or 0.
 */
static void look_at_newcomer(const mad_state_card *entry, bool *is_newcomer,
                             mad_handle *found) {
    if (!*is_newcomer || entry == nullptr) {
        return;
    }
    const bool is_mixer = (entry->card.caps & MAD_CAP_MIXER) != 0;
    if (is_mixer && !mad_card_works(entry)) {
        return;
    }
    *is_newcomer = false;
    if (is_mixer && (found->value == 0 || entry->handle.value < found->value)) {
        *found = entry->handle;
    }
}

/**
 * Registers next to each other that are written together.
 */
typedef struct register_group {
    /** The first one. */
    uint8_t address;

    /** How many there are. */
    uint8_t count;
} register_group;

/** Every register that holds a setting, in the order in which they are
 * written. A card is only enabled once it has all the others. */
static const register_group GROUPS[] = {
    {MAD_REG_INPUT_GAIN_1, MAD_MIXER_INPUTS},
    {MAD_REG_INPUT_PAN_1, MAD_MIXER_INPUTS},
    {MAD_REG_INPUT_ENABLE, 1},
    {MAD_REG_GAIN_L, 3},
    {MAD_REG_CONTROL, 1}};

/** How many groups there are. */
static constexpr size_t GROUP_COUNT = sizeof GROUPS / sizeof GROUPS[0];

/**
 * Works out the settings that a card should have.
 *
 * @internal
 * If the default setup is not in charge, a new card stays disabled until a
 * controller enables it. It may still be enabled from another system.
 *
 * @param bridge The coordinator.
 * @param entry The card's entry in the state.
 * @param settings The settings that it has.
 * @param is_newcomer Whether it has just been added.
 * @return The settings that it should have. Whatever is not for the coordinator
 * to decide is as it was.
 */
static mad_card_settings settle(const mad_bridge *bridge,
                                const mad_state_card *entry,
                                const mad_card_settings *settings,
                                bool is_newcomer) {
    const mad_state *state = &bridge->store.current;
    const mad_remembered *gift =
        mad_memory_find_gift(bridge, entry->bridge, entry->card.id);
    mad_card_settings wanted = *settings;
    if (gift != nullptr) {
        wanted = gift->give_all ? gift->settings : *settings;
        wanted.enable = gift->settings.enable;
        wanted.input_enable = gift->settings.input_enable;
    } else if (is_newcomer && !state->defaults_apply) {
        wanted.enable = 0;
        wanted.input_enable = 0;
    }
    if (mad_defaults_are_used(state)) {
        const mad_defaults defaults = mad_defaults_for(state, entry);
        wanted.enable = defaults.enable;
        wanted.input_enable = defaults.input_enable;
    }
    return wanted;
}

/**
 * Finds the next registers in which a card differs from what it should have.
 *
 * @param settings The settings that it has.
 * @param wanted The settings that it should have.
 * @param command Where to put what to write.
 * @return Whether there are any.
 */
static bool find_difference(mad_card_settings *settings,
                            mad_card_settings *wanted, mad_command *command) {
    for (size_t i = 0; i < GROUP_COUNT; ++i) {
        bool differs = false;
        for (uint8_t j = 0; j < GROUPS[i].count; ++j) {
            const uint8_t address = (uint8_t)(GROUPS[i].address + 2 * j);
            const uint16_t value = *mad_setting_at(wanted, address);
            command->values[j] = value;
            differs |= *mad_setting_at(settings, address) != value;
        }
        if (differs) {
            command->opcode = MAD_OPCODE_WRITE;
            command->address = GROUPS[i].address;
            command->count = GROUPS[i].count;
            return true;
        }
    }
    return false;
}

/**
 * Notes what a command has written. Registers that hold no setting don't
 * matter.
 *
 * @param settings The settings to change.
 * @param command The command.
 */
static void apply(mad_card_settings *settings, const mad_command *command) {
    for (uint8_t i = 0; i < command->count; ++i) {
        const uint8_t address = (uint8_t)(command->address + 2 * i);
        uint16_t *setting = mad_setting_at(settings, address);
        if (setting != nullptr) {
            *setting = address == MAD_REG_CONTROL
                           ? command->values[i] & MAD_CONTROL_ENABLE
                           : command->values[i];
        }
    }
}

/**
 * Whether what a bridge says about its card's settings can be compared with
 * what they should be.
 *
 * @param message What the bridge says.
 * @param entry The card's entry.
 * @return Whether it can.
 */
static bool can_compare(const mad_bridge_message *message,
                        const mad_state_card *entry) {
    return entry != nullptr && message->sender.has_card &&
           !message->settings_lost && message->card.id == entry->card.id;
}

/**
 * Whether a peer's card can be written to now.
 *
 * @param peer The peer, or nullptr.
 * @param entry Its card's entry, or nullptr.
 * @param now The current time.
 * @return Whether it can.
 */
static bool is_reachable(const mad_peer *peer, const mad_state_card *entry,
                         mad_instant now) {
    return peer != nullptr && mad_peer_counts(peer) && peer->described &&
           peer->place == MAD_PLACE_IN && can_compare(&peer->message, entry) &&
           mad_instant_reached(peer->write_from, now);
}

/**
 * Gives the coordinator's own card the settings that it should have.
 *
 * @param bridge The coordinator.
 */
static void set_own_card(mad_bridge *bridge) {
    const mad_state *state = &bridge->store.current;
    const mad_state_card *entry = mad_state_find_card(state, bridge->config.id);
    bool *is_newcomer = &bridge->coordination.coordinator.own_is_newcomer;
    mad_bridge_message own = mad_bridge_describe(bridge);
    if (!can_compare(&own, entry)) {
        return;
    }
    mad_card_settings wanted =
        settle(bridge, entry, &own.settings, *is_newcomer);
    mad_command command = {};
    while (find_difference(&own.settings, &wanted, &command)) {
        mad_card_write(&bridge->card, command.address, command.values,
                       command.count);
        apply(&own.settings, &command);
    }
    mad_memory_given(bridge, bridge->config.id);
    // The default setup still has to look at a new mixer that is not READY.
    *is_newcomer = *is_newcomer && state->defaults_apply;
}

/**
 * Sends a peer the next command that its card needs.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 * @param peer The peer.
 * @return Whether there was one.
 */
static bool set_card(mad_bridge *bridge, mad_instant now, mad_peer *peer) {
    const mad_state *state = &bridge->store.current;
    const mad_state_card *entry = mad_state_find_card(state, peer->id);
    mad_bridge_message *message = &peer->message;
    if (!is_reachable(peer, entry, now)) {
        return false;
    }
    mad_card_settings wanted =
        settle(bridge, entry, &message->settings, peer->is_newcomer);
    mad_command command = {.target = entry->handle};
    if (find_difference(&message->settings, &wanted, &command)) {
        mad_commands_ask(&bridge->commands, now, MAD_USER_SETUP, peer->id,
                         &command);
        return true;
    }
    mad_memory_given(bridge, peer->id);
    peer->is_newcomer = peer->is_newcomer && state->defaults_apply;
    return false;
}

/**
 *
 */
void mad_setup_add_routes(mad_bridge *bridge, mad_state *state) {
    if (!mad_defaults_are_used(state)) {
        return;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    mad_handle new_mixer = {};
    look_at_newcomer(mad_state_find_card(state, bridge->config.id),
                     &coordinator->own_is_newcomer, &new_mixer);
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        look_at_newcomer(mad_state_find_card(state, peer->id),
                         &peer->is_newcomer, &new_mixer);
    }
    mad_defaults_add_routes(state, coordinator->capacity, new_mixer);
}

/**
 * Carries out the next command that a controller has sent and that can be
 * carried out now.
 *
 * @internal
 * A card that can't be reached doesn't hold up the others. Its commands stay in
 * order, because none of them can be sent. If it is removed, they are dropped.
 *
 * @param bridge The coordinator.
 * @param now The current time.
 */
static void send_queued(mad_bridge *bridge, mad_instant now) {
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    uint8_t at = 0;
    while (at < mad_queue_count(&coordinator->queue)) {
        const mad_command *command = mad_queue_at(&coordinator->queue, at);
        const mad_state_card *entry =
            mad_state_find_handle(&bridge->store.current, command->target);
        const bool is_there = entry != nullptr && entry->present;
        if (is_there && !mad_same_bridge(entry->bridge, bridge->config.id)) {
            const mad_peer *peer = mad_peers_get(&bridge->peers, entry->bridge);
            if (is_reachable(peer, entry, now)) {
                coordinator->sends_queued = true;
                coordinator->sent_at = at;
                mad_commands_ask(&bridge->commands, now, MAD_USER_SETUP,
                                 peer->id, command);
                return;
            }
            ++at;
            continue;
        }
        if (is_there) {
            mad_card_write(&bridge->card, command->address, command->values,
                           command->count);
        }
        mad_queue_remove(&coordinator->queue, at);
    }
}

/**
 *
 */
void mad_setup_write_cards(mad_bridge *bridge, mad_instant now) {
    if (bridge->store.next_waiting ||
        mad_commands_is_active(&bridge->commands, MAD_USER_SETUP)) {
        return;
    }
    set_own_card(bridge);
    for (size_t i = 0; bridge->link_up && i < bridge->peers.count; ++i) {
        if (set_card(bridge, now, &bridge->peers.list[i])) {
            return;
        }
    }
    send_queued(bridge, now);
}

/**
 *
 */
void mad_setup_poll(mad_bridge *bridge, mad_instant now) {
    const mad_command_request *request =
        mad_commands_take_ended(&bridge->commands, MAD_USER_SETUP);
    if (request == nullptr) {
        return;
    }
    mad_coordinator *coordinator = &bridge->coordination.coordinator;
    if (coordinator->sends_queued) {
        // Without an answer, it stays in the queue and is sent again.
        coordinator->sends_queued = false;
        if (request->reply.result != MAD_RESULT_NO_ANSWER) {
            mad_queue_remove(&coordinator->queue, coordinator->sent_at);
        }
    }
    mad_peer *peer = mad_peers_find(&bridge->peers, request->target);
    if (peer == nullptr) {
        return;
    }
    if (request->reply.result != MAD_RESULT_SUCCESS) {
        peer->write_from = mad_instant_after(now, RETRY_DELAY);
        return;
    }
    // The peer says so itself a little later. Until then, this is known.
    apply(&peer->message.settings, &request->command);
    mad_memory_hear(bridge, peer);
    coordinator->review_due = now;
}

/**
 *
 */
void mad_setup_match_memory(mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    if (!mad_defaults_are_used(held)) {
        return;
    }
    for (size_t i = 0; i < bridge->memory.count; ++i) {
        mad_remembered *known = &bridge->memory.cards[i];
        const mad_state_card *entry = mad_state_find_card(held, known->bridge);
        if (entry != nullptr && entry->card.id == known->card_id) {
            const mad_defaults wanted = mad_defaults_for(held, entry);
            known->settings.enable = wanted.enable;
            known->settings.input_enable = wanted.input_enable;
        }
    }
}
