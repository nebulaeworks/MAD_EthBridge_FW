#include "controller/controller.h"

#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "contract/writes.h"
#include "host.h"
#include "written.h"

/** How long a route may take until it counts as refused. */
static constexpr uint64_t ROUTE_LIMIT = 2 * MAD_SECOND;

/**
 * Notes how the last route that the controller has applied has got on.
 *
 * @internal
 * A route that the state shows as refused may still be the one from before, so
 * it gets the full time as well.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
static void follow_route(mad_controller *controller,
                         const mad_controller_world *world) {
    mad_applied_route *applied = &controller->applied;
    if (applied->progress != MAD_ROUTE_BUSY) {
        return;
    }
    if (mad_instant_reached(mad_instant_after(applied->since, ROUTE_LIMIT),
                            world->now)) {
        applied->progress = MAD_ROUTE_REFUSED;
        return;
    }
    const mad_state_route *route = mad_state_find_route(
        &world->store->current, applied->dest, applied->input);
    const uint16_t source = route != nullptr ? route->source.value : 0;
    if (source == applied->source.value &&
        (route == nullptr || !route->refused)) {
        applied->progress = MAD_ROUTE_DONE;
    }
}

/**
 * Compares what the controller has written with the shared state, if that has
 * changed.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
static void notice_state(mad_controller *controller,
                         const mad_controller_world *world) {
    const mad_store *store = world->store;
    const mad_state_version held = mad_store_held(store)->version;
    if (!mad_state_version_equal(held, controller->compared) ||
        store->next_waiting != controller->was_waiting) {
        controller->compared = held;
        controller->was_waiting = store->next_waiting;
        follow_route(controller, world);
        mad_written_compare(controller, world);
    }
}

/**
 * Ends the controller's command, so that the outcome can be written to its
 * mailbox.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param reply How it went.
 */
static void complete(mad_controller *controller,
                     const mad_controller_world *world,
                     const mad_command_reply *reply) {
    const mad_command *command = &controller->command;
    const bool is_success = reply->result == MAD_RESULT_SUCCESS;
    const bool is_host = command->target.value == MAD_HOST_HANDLE;
    controller->reply = *reply;
    if (command->opcode == MAD_OPCODE_WRITE) {
        uint16_t apply = 0;
        mad_write_find(command, MAD_HOST_REG_ROUTE_APPLY, &apply);
        if (is_host && apply == 1) {
            mad_applied_route *applied = &controller->applied;
            applied->progress = is_success ? MAD_ROUTE_BUSY : MAD_ROUTE_REFUSED;
            applied->dest.value = command->route_dest;
            applied->input = command->route_input;
            applied->source.value = command->route_source;
            applied->since = world->now;
        }
        if (is_success) {
            mad_written_note(controller, world, command);
        }
        follow_route(controller, world);
    } else if (!is_host) {
        mad_written_show(controller, command, &controller->reply);
    }
    controller->stage =
        reply->count > 0 ? MAD_MAILBOX_WRITE_DATA : MAD_MAILBOX_WRITE_RESULT;
}

/**
 * Ends the controller's command without any values.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param result How it went.
 */
static void complete_with(mad_controller *controller,
                          const mad_controller_world *world,
                          mad_result result) {
    const mad_command_reply reply = {.result = result};
    complete(controller, world, &reply);
}

/**
 * Has a bridge carry out the controller's command. If that is this one, it is
 * handed over by mad_controller_poll().
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param target The bridge that has to, which can be this one, or none.
 */
static void pass_on(mad_controller *controller,
                    const mad_controller_world *world, mad_bridge_id target) {
    if (mad_bridge_id_is_none(target)) {
        complete_with(controller, world, MAD_RESULT_NO_ANSWER);
        return;
    }
    controller->stage = MAD_MAILBOX_WORK;
    if (mad_same_bridge(target, world->remembered_settings_world.own)) {
        controller->own.stage = MAD_OWN_TO_DO;
    } else {
        mad_requests_ask(world->requests, world->now, MAD_USER_CONTROLLER,
                         target, &controller->command);
    }
}

/**
 * Keeps the selections that a command writes, and leaves only the rest in it.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param command The command, which writes Host registers.
 * @return Whether it could be done. If not, nothing has changed.
 */
static bool take_selections(mad_controller *controller,
                            const mad_controller_world *world,
                            mad_command *command) {
    mad_selection *selection = &controller->selection;
    uint16_t index = 0;
    if (mad_write_find(command, MAD_HOST_REG_CARD_INDEX, &index) &&
        !mad_host_select_card(world, selection, index)) {
        return false;
    }
    mad_write_find(command, MAD_HOST_REG_ROUTE_DEST,
                   &selection->route_dest.value);
    mad_write_find(command, MAD_HOST_REG_ROUTE_INPUT, &selection->route_input);
    mad_write_find(command, MAD_HOST_REG_ROUTE_SOURCE,
                   &selection->route_source.value);
    command->route_dest = selection->route_dest.value;
    command->route_input = selection->route_input;
    command->route_source = selection->route_source.value;

    // What comes before the last selection only reads.
    const unsigned end = command->address + 2U * command->count;
    if (command->address < MAD_HOST_REG_ROUTE_APPLY &&
        end > MAD_HOST_REG_CARD_INDEX) {
        const uint8_t skipped =
            (uint8_t)((MAD_HOST_REG_ROUTE_APPLY - command->address) / 2);
        const uint8_t left =
            (uint8_t)(command->count > skipped ? command->count - skipped : 0);
        for (uint8_t i = 0; i < left; ++i) {
            command->values[i] = command->values[i + skipped];
        }
        command->address = MAD_HOST_REG_ROUTE_APPLY;
        command->count = left;
    }
    return true;
}

/**
 * Carries out a command for the Host, or passes it on.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
static void use_host(mad_controller *controller,
                     const mad_controller_world *world) {
    mad_command *command = &controller->command;
    if (command->opcode == MAD_OPCODE_READ) {
        mad_selection *selection = &controller->selection;
        if (!selection->has_card) {
            // From now on, this one stays selected.
            (void)mad_host_select_card(world, selection, 0);
        }
        mad_command_reply reply = {.count = command->count};
        for (uint8_t i = 0; i < command->count; ++i) {
            reply.values[i] = mad_written_read_host(
                controller, world, (uint8_t)(command->address + 2 * i));
        }
        complete(controller, world, &reply);
    } else if (!take_selections(controller, world, command)) {
        complete_with(controller, world, MAD_RESULT_REFUSED);
    } else if (command->count == 0) {
        complete_with(controller, world, MAD_RESULT_SUCCESS);
    } else {
        pass_on(controller, world, world->follows);
    }
}

/**
 * Has a command for a card carried out.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
static void use_card(mad_controller *controller,
                     const mad_controller_world *world) {
    const mad_command *command = &controller->command;
    const mad_state_card *entry =
        mad_state_find_handle(mad_store_held(world->store), command->target);
    if (entry == nullptr) {
        complete_with(controller, world, MAD_RESULT_UNKNOWN_TARGET);
        return;
    }
    const mad_write_use use = mad_write_examine(command, entry->card.caps);
    if (use.is_refused) {
        complete_with(controller, world, MAD_RESULT_REFUSED);
    } else if (!entry->present) {
        complete_with(controller, world, MAD_RESULT_NO_ANSWER);
    } else {
        pass_on(controller, world,
                use.needs_coordinator ? world->follows : entry->bridge);
    }
}

/**
 * Takes a command from the controller's mailbox.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param mailbox The registers from MBOX_STATUS on.
 */
static void take_command(mad_controller *controller,
                         const mad_controller_world *world,
                         const uint16_t *mailbox) {
    mad_command *command = &controller->command;
    controller->stage = MAD_MAILBOX_IDLE;
    if (mailbox[0] != MAD_MAILBOX_PENDING) {
        return;
    }
    const uint16_t address =
        mailbox[(MAD_REG_MBOX_REG - MAD_REG_MBOX_STATUS) / 2];
    const uint16_t length =
        mailbox[(MAD_REG_MBOX_LENGTH - MAD_REG_MBOX_STATUS) / 2];
    const uint16_t opcode =
        mailbox[(MAD_REG_MBOX_OPCODE - MAD_REG_MBOX_STATUS) / 2];
    const mad_state_card *own = mad_state_find_card(
        &world->store->current, world->remembered_settings_world.own);
    const mad_command empty = {};
    *command = empty;
    command->target.value =
        mailbox[(MAD_REG_MBOX_TARGET - MAD_REG_MBOX_STATUS) / 2];
    if (own != nullptr) {
        command->controller = own->handle;
    }
    if (address > UINT8_MAX || length == 0 || length > MAD_VALUES_MAX ||
        opcode > MAD_OPCODE_READ) {
        complete_with(controller, world, MAD_RESULT_REFUSED);
        return;
    }
    command->address = (uint8_t)address;
    command->count = (uint8_t)length;
    command->opcode = (mad_opcode)opcode;
    const uint16_t *data =
        &mailbox[(MAD_REG_MBOX_DATA_1 - MAD_REG_MBOX_STATUS) / 2];
    for (uint8_t i = 0; opcode == MAD_OPCODE_WRITE && i < length; ++i) {
        command->values[i] = data[i];
    }
    if (!mad_write_is_in_range(command)) {
        complete_with(controller, world, MAD_RESULT_REFUSED);
    } else if (command->target.value == MAD_HOST_HANDLE) {
        use_host(controller, world);
    } else {
        use_card(controller, world);
    }
}

/**
 * Asks the card for what the current stage needs.
 *
 * @param controller The controller, which is reading or writing the mailbox.
 * @param world What the bridge knows.
 */
static void ask(mad_controller *controller, const mad_controller_world *world) {
    const mad_command_reply *reply = &controller->reply;
    mad_transfer transfer = {
        .user = MAD_USER_MAILBOX, .is_write = true, .count = 1};
    switch (controller->stage) {
    case MAD_MAILBOX_READ:
        transfer.is_write = false;
        transfer.address = MAD_REG_MBOX_STATUS;
        transfer.count = MAD_MAILBOX_REGISTERS;
        break;
    case MAD_MAILBOX_WRITE_DATA:
        transfer.address = MAD_REG_MBOX_DATA_1;
        transfer.count = reply->count;
        for (uint8_t i = 0; i < reply->count; ++i) {
            transfer.values[i] = reply->values[i];
        }
        break;
    case MAD_MAILBOX_WRITE_RESULT:
        transfer.address = MAD_REG_MBOX_RESULT;
        transfer.values[0] = reply->result;
        break;
    case MAD_MAILBOX_IDLE:
    case MAD_MAILBOX_WORK:
    case MAD_MAILBOX_WRITE_STATUS:
    default:
        transfer.address = MAD_REG_MBOX_STATUS;
        transfer.values[0] = MAD_MAILBOX_COMPLETE;
        break;
    }
    mad_card_ask(world->card, world->now, &transfer);
    controller->is_asked = true;
}

/**
 * Goes on once the card has done what the current stage needs.
 *
 * @param controller The controller, which is reading or writing the mailbox.
 * @param world What the bridge knows.
 */
static void advance(mad_controller *controller,
                    const mad_controller_world *world) {
    switch (controller->stage) {
    case MAD_MAILBOX_READ:
        take_command(controller, world, world->card->transfer.values);
        break;
    case MAD_MAILBOX_WRITE_DATA:
        controller->stage = MAD_MAILBOX_WRITE_RESULT;
        break;
    case MAD_MAILBOX_WRITE_RESULT:
        controller->stage = MAD_MAILBOX_WRITE_STATUS;
        break;
    case MAD_MAILBOX_IDLE:
    case MAD_MAILBOX_WORK:
    case MAD_MAILBOX_WRITE_STATUS:
    default:
        controller->stage = MAD_MAILBOX_IDLE;
        break;
    }
}

/**
 * Finds out how the command went that another bridge, or the card, is carrying
 * out.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @return Whether it has ended.
 */
static bool finish_work(mad_controller *controller,
                        const mad_controller_world *world) {
    if (controller->own.stage == MAD_OWN_REPLIED) {
        controller->own.stage = MAD_OWN_NONE;
        complete(controller, world, &controller->own.reply);
        return true;
    }
    const mad_command_request *request =
        mad_requests_take_ended(world->requests, MAD_USER_CONTROLLER);
    if (request == nullptr) {
        return false;
    }
    complete(controller, world, &request->reply);
    return true;
}

/**
 * Begins to read the next command from the mailbox, if there is one and
 * there is room for what it may write.
 *
 * @param controller The controller, which waits for a command.
 * @param world What the bridge knows.
 * @return Whether it has begun.
 */
static bool begin_reading(mad_controller *controller,
                          const mad_controller_world *world) {
    if (!controller->has_command) {
        return false;
    }
    follow_route(controller, world);
    mad_written_compare(controller, world);
    if (!mad_written_has_room(controller)) {
        return false;
    }
    controller->has_command = false;
    controller->stage = MAD_MAILBOX_READ;
    return true;
}

/**
 * Takes the next step with the mailbox.
 *
 * @param controller The controller, whose card is a controller that runs.
 * @param world What the bridge knows.
 * @return Whether there may be another one at once.
 */
static bool take_step(mad_controller *controller,
                      const mad_controller_world *world) {
    mad_card *card = world->card;
    if (controller->stage == MAD_MAILBOX_WORK) {
        return finish_work(controller, world);
    }
    if (controller->is_asked) {
        // It only fails if the card stops, and then all of this starts again.
        if (mad_card_take_transfer(card, MAD_USER_MAILBOX) !=
            MAD_TRANSFER_DONE) {
            return false;
        }
        controller->is_asked = false;
        advance(controller, world);
        return true;
    }
    if (card->transfer_stage != MAD_TRANSFER_NONE) {
        return false;
    }
    if (controller->stage == MAD_MAILBOX_IDLE &&
        !begin_reading(controller, world)) {
        return false;
    }
    ask(controller, world);
    return false;
}

/**
 * @internal
 * A card may have shown a command before the bridge looked at its interrupts,
 * so the mailbox is read once in any case.
 */
const mad_command *mad_controller_poll(mad_controller *controller,
                                       const mad_controller_world *world) {
    mad_card *card = world->card;
    const bool is_active = card->phase == MAD_CARD_RUNNING &&
                           (card->identity.caps & MAD_CAP_HID) != 0;
    if (is_active != controller->is_active ||
        (is_active && card->restarts != controller->restarts)) {
        memset(controller, 0, sizeof *controller);
        // Whatever it was doing with the card has failed. Without this, nobody
        // else could use the card again.
        (void)mad_card_take_transfer(card, MAD_USER_MAILBOX);
        mad_requests_cancel(world->requests, MAD_USER_CONTROLLER);
        controller->is_active = is_active;
        controller->restarts = card->restarts;
        controller->has_command = is_active;
    }
    if (!is_active) {
        return nullptr;
    }
    if (mad_card_take_interrupts(card, MAD_INT_MAILBOX) != 0) {
        controller->has_command = true;
    }
    notice_state(controller, world);
    bool goes_on = true;
    while (goes_on) {
        goes_on = take_step(controller, world);
        if (controller->own.stage == MAD_OWN_TO_DO) {
            controller->own.stage = MAD_OWN_RUNNING;
            return &controller->command;
        }
    }
    return nullptr;
}

/**
 * @internal
 * A reply only counts while the controller waits for one. Otherwise it is from
 * before the controller restarted, and is dropped.
 */
void mad_controller_take_reply(mad_controller *controller,
                               const mad_command_reply *reply) {
    if (controller->own.stage == MAD_OWN_RUNNING) {
        controller->own.stage = MAD_OWN_REPLIED;
        controller->own.reply = *reply;
    }
}

/**
 *
 */
mad_instant mad_controller_next_poll(const mad_controller *controller) {
    const mad_instant never = {MAD_NEVER};
    return controller->is_active && controller->has_command &&
                   controller->stage == MAD_MAILBOX_IDLE &&
                   !mad_written_has_room(controller)
               ? mad_written_next_end(controller)
               : never;
}
