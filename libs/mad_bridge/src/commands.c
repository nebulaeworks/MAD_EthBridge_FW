#include "internal.h"
#include "mad_bridge/registers.h"
#include "time_units.h"

/** How long to wait for a reply before sending a command again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send a command in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

/** How long a bridge remembers a command that it has carried out. */
static constexpr uint64_t REMEMBER = 1 * MAD_SECOND;

/** The first address that is kept for the mailbox. */
static constexpr unsigned MAILBOX = 0x80;

/**
 * Whether a command can be written to the card.
 *
 * @internal
 * Every register has to hold a setting, for now. The coordinator has to know
 * about any change to CONTROL and INPUT_ENABLE, so no other bridge may write
 * them.
 *
 * @param command The command.
 * @param is_from_coordinator Whether the bridge's coordinator has sent it.
 * @return Whether it can.
 */
static bool is_allowed(const mad_command *command, bool is_from_coordinator) {
    if (command->opcode != MAD_OPCODE_WRITE) {
        return false;
    }
    mad_card_settings any;
    for (uint8_t i = 0; i < command->count; ++i) {
        const unsigned address = command->address + 2U * i;
        const bool is_kept =
            address == MAD_REG_CONTROL || address == MAD_REG_INPUT_ENABLE;
        if (address >= MAILBOX ||
            mad_setting_at(&any, (uint8_t)address) == nullptr ||
            (is_kept && !is_from_coordinator)) {
            return false;
        }
    }
    return true;
}

/**
 * Carries out a command.
 *
 * @param bridge The bridge.
 * @param source Who sent it.
 * @param command The command.
 * @return How it went.
 */
static mad_result carry_out(mad_bridge *bridge, mad_bridge_id source,
                            const mad_command *command) {
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(&bridge->store), bridge->config.id);
    if (entry == nullptr || entry->handle.value != command->target.value ||
        entry->card.id != bridge->card.identity.id) {
        return MAD_RESULT_UNKNOWN_TARGET;
    }
    if (!is_allowed(command,
                    mad_same_bridge(source, bridge->coordination.follows))) {
        return MAD_RESULT_REFUSED;
    }
    mad_card_write(&bridge->card, command->address, command->values,
                   command->count);
    return MAD_RESULT_SUCCESS;
}

/**
 * Finds the record of a command that has been received before, or room for a
 * new one.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param source Who sent it.
 * @param id Its REQUEST_ID.
 * @return The record, or nullptr if there is no room. It is not in use if the
 * command is new.
 */
static mad_command_record *find_record(mad_bridge *bridge, mad_instant now,
                                       mad_bridge_id source, uint16_t id) {
    mad_command_record *room = nullptr;
    for (size_t i = 0; i < MAD_COMMANDS_MAX; ++i) {
        mad_command_record *record = &bridge->coordination.commands[i];
        if (record->in_use &&
            mad_instant_reached(mad_instant_after(record->taken_at, REMEMBER),
                                now)) {
            record->in_use = false;
        }
        if (!record->in_use) {
            room = room == nullptr ? record : room;
        } else if (record->id == id &&
                   mad_same_bridge(record->source, source)) {
            return record;
        }
    }
    return room;
}

/**
 *
 */
void mad_commands_ask(mad_bridge *bridge, mad_instant now, mad_bridge_id target,
                      const mad_command *command) {
    mad_command_request *request = &bridge->coordination.command;
    request->active = true;
    request->target = target;
    request->command = *command;
    request->id = mad_bridge_next_request_id(bridge);
    request->sent = 0;
    request->due = now;
}

/**
 *
 */
void mad_commands_cancel(mad_bridge *bridge) {
    bridge->coordination.command.active = false;
}

/**
 *
 */
void mad_commands_lose_link(mad_bridge *bridge) {
    mad_commands_cancel(bridge);
    for (size_t i = 0; i < MAD_COMMANDS_MAX; ++i) {
        bridge->coordination.commands[i].reply_due = false;
    }
}

/**
 *
 */
void mad_commands_take_request(mad_bridge *bridge, mad_instant now,
                               mad_bridge_id source,
                               const mad_control_header *header,
                               const uint8_t *body) {
    mad_command command;
    if (!mad_read_command(body, header->length, &command)) {
        return;
    }
    mad_command_record *record =
        find_record(bridge, now, source, header->request_id);
    if (record == nullptr) {
        return;
    }
    if (!record->in_use) {
        record->in_use = true;
        record->source = source;
        record->id = header->request_id;
        record->result = carry_out(bridge, source, &command);
    }
    record->taken_at = now;
    record->reply_due = true;
}

/**
 *
 */
mad_command_outcome mad_commands_take_reply(mad_bridge *bridge,
                                            mad_bridge_id source,
                                            const mad_control_header *header) {
    mad_command_request *request = &bridge->coordination.command;
    if (!request->active || request->sent == 0 ||
        !mad_same_bridge(source, request->target) ||
        header->request_id != request->id) {
        return MAD_COMMAND_NOT_ENDED;
    }
    request->active = false;
    return header->result == MAD_RESULT_SUCCESS ? MAD_COMMAND_DONE
                                                : MAD_COMMAND_FAILED;
}

/**
 *
 */
mad_command_outcome mad_commands_poll(mad_bridge *bridge, mad_instant now) {
    mad_command_request *request = &bridge->coordination.command;
    if (!request->active || request->sent < TRIES ||
        !mad_instant_reached(request->due, now)) {
        return MAD_COMMAND_NOT_ENDED;
    }
    request->active = false;
    return MAD_COMMAND_FAILED;
}

/**
 *
 */
bool mad_commands_send(mad_bridge *bridge, mad_instant now,
                       mad_action *action) {
    mad_coordination *coordination = &bridge->coordination;
    for (size_t i = 0; i < MAD_COMMANDS_MAX; ++i) {
        mad_command_record *record = &coordination->commands[i];
        if (record->reply_due) {
            record->reply_due = false;
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size = mad_write_command_reply_frame(
                record->result, bridge->config.id, record->source, record->id,
                action->frame);
            return true;
        }
    }
    mad_command_request *request = &coordination->command;
    if (!request->active || !mad_instant_reached(request->due, now)) {
        return false;
    }
    ++request->sent;
    request->due = mad_instant_after(now, REPLY_TIMEOUT);
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size =
        mad_write_command_frame(&request->command, bridge->config.id,
                                request->target, request->id, action->frame);
    return true;
}

/**
 * @internal
 * Replies are sent as soon as their commands have been carried out, so there is
 * never one left to wait for.
 */
mad_instant mad_commands_next_poll(const mad_bridge *bridge) {
    const mad_instant never = {MAD_NEVER};
    const mad_command_request *request = &bridge->coordination.command;
    return request->active ? request->due : never;
}
