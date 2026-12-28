#include "written.h"

#include "base/time_units.h"
#include "contract/registers.h"
#include "contract/writes.h"
#include "host.h"

/** How long a value is kept at most. By then, it has either taken effect, or
 * something has prevented it. */
static constexpr uint64_t KEPT_FOR = 2 * MAD_SECOND;

/** The most registers that one command can write and that take a while to take
 * effect. */
static constexpr uint8_t MOST_AT_ONCE = 5;

/** What stands for the Host. */
static const mad_handle HOST = {MAD_HOST_HANDLE};

/**
 * Finds a value that the controller has written.
 *
 * @param controller The controller.
 * @param target The card, or the Host.
 * @param address The register.
 * @param about Which card a Host register is about, or 0.
 * @param input The input on that card, or 0.
 * @return The value's place, or their number if there is none.
 */
static uint8_t find(const mad_controller *controller, mad_handle target,
                    uint8_t address, mad_handle about, uint16_t input) {
    uint8_t at = 0;
    while (at < controller->written_count) {
        const mad_written *written = &controller->written[at];
        if (written->target.value == target.value &&
            written->address == address &&
            written->about.value == about.value && written->input == input) {
            break;
        }
        ++at;
    }
    return at;
}

/**
 * Keeps a value that the controller has written, in place of any that it has
 * written to the same register before.
 *
 * @param controller The controller.
 * @param written The value.
 */
static void keep(mad_controller *controller, const mad_written *written) {
    const uint8_t at = find(controller, written->target, written->address,
                            written->about, written->input);
    if (at == MAD_WRITTEN_MAX) {
        return;
    }
    const bool is_repeated = at < controller->written_count;
    if (!is_repeated) {
        ++controller->written_count;
    }
    controller->written[at] = *written;
    controller->written[at].is_repeated = is_repeated;
}

/**
 * The source of an input, as the controller sees it.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param dest The card with the input.
 * @param input The input.
 * @return The source, or 0.
 */
static mad_handle source_of(const mad_controller *controller,
                            const mad_controller_world *world, mad_handle dest,
                            uint16_t input) {
    const uint8_t at =
        find(controller, HOST, MAD_HOST_REG_ROUTE_SOURCE, dest, input);
    const mad_selection selection = {.route_dest = dest, .route_input = input};
    const mad_handle source = {
        at < controller->written_count
            ? controller->written[at].value
            : mad_host_read(world, &selection, MAD_HOST_REG_ROUTE_SOURCE)};
    return source;
}

/**
 * The frame size requested for the stream of a card, as the shared state has
 * it.
 *
 * @param world What the bridge knows.
 * @param source The card, or 0.
 * @return The size, or 0.
 */
static uint16_t size_request_of(const mad_controller_world *world,
                                mad_handle source) {
    const mad_state_card *card =
        mad_state_find_handle(mad_store_held(world->store), source);
    return card != nullptr ? card->size_request : 0;
}

/**
 * Whether a value has taken effect.
 *
 * @param world What the bridge knows.
 * @param written The value.
 * @return Whether it has, or its card is no longer listed.
 */
static bool has_taken_effect(const mad_controller_world *world,
                             const mad_written *written) {
    if (written->target.value == MAD_HOST_HANDLE) {
        const mad_selection selection = {.route_dest = written->about,
                                         .route_input = written->input};
        return written->value ==
               (written->address == MAD_HOST_REG_SIZE_REQUEST
                    ? size_request_of(world, written->about)
                    : mad_host_read(world, &selection, written->address));
    }
    const mad_state_card *card =
        mad_state_find_handle(mad_store_held(world->store), written->target);
    if (card == nullptr) {
        return true;
    }
    const mad_card_settings *settings = mad_remembered_settings_find(
        world->remembered_settings, &world->remembered_settings_world,
        card->bridge, card->card.id);
    return settings != nullptr &&
           written->value == (written->address == MAD_REG_CONTROL
                                  ? settings->enable
                                  : settings->input_enable);
}

/**
 * Notes what the controller has written to Host registers.
 *
 * @internal
 * A new source starts with a safe delay, so an earlier DELAY_REQUEST reads 0
 * unless it is written as well.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 * @param command The command.
 */
static void note_host(mad_controller *controller,
                      const mad_controller_world *world,
                      const mad_command *command) {
    const mad_handle dest = {command->route_dest};
    const uint16_t input = command->route_input;
    mad_written written = {.target = HOST, .since = world->now};

    written.address = MAD_HOST_REG_RATE_REQUEST;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }
    written.address = MAD_HOST_REG_NETWORK_TIME;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }

    mad_handle source = source_of(controller, world, dest, input);
    written.about = dest;
    written.input = input;
    uint16_t apply = 0;
    mad_write_find(command, MAD_HOST_REG_ROUTE_APPLY, &apply);
    if (apply == 1) {
        const bool is_new = source.value != command->route_source;
        source.value = command->route_source;
        written.address = MAD_HOST_REG_ROUTE_SOURCE;
        written.value = source.value;
        keep(controller, &written);
        if (is_new) {
            written.address = MAD_HOST_REG_DELAY_REQUEST;
            written.value = 0;
            keep(controller, &written);
        }
    }
    written.address = MAD_HOST_REG_DELAY_REQUEST;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }
    written.address = MAD_HOST_REG_ALIGN_GROUP;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }
    written.address = MAD_HOST_REG_SIZE_REQUEST;
    written.about = source;
    written.input = 0;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }
}

/**
 * @internal
 * Any other register of a card has the value by the time the command ends.
 */
void mad_written_note(mad_controller *controller,
                      const mad_controller_world *world,
                      const mad_command *command) {
    if (command->target.value == MAD_HOST_HANDLE) {
        note_host(controller, world, command);
        return;
    }
    mad_written written = {.target = command->target, .since = world->now};
    written.address = MAD_REG_CONTROL;
    if (mad_write_find(command, written.address, &written.value)) {
        written.value &= MAD_CONTROL_ENABLE;
        keep(controller, &written);
    }
    written.address = MAD_REG_INPUT_ENABLE;
    if (mad_write_find(command, written.address, &written.value)) {
        keep(controller, &written);
    }
}

/**
 *
 */
void mad_written_compare(mad_controller *controller,
                         const mad_controller_world *world) {
    uint8_t kept = 0;
    for (uint8_t i = 0; i < controller->written_count; ++i) {
        const mad_written written = controller->written[i];
        const bool is_over =
            mad_instant_reached(mad_instant_after(written.since, KEPT_FOR),
                                world->now) ||
            (!written.is_repeated && has_taken_effect(world, &written));
        if (!is_over) {
            controller->written[kept++] = written;
        }
    }
    controller->written_count = kept;
}

/**
 *
 */
bool mad_written_has_room(const mad_controller *controller) {
    return (size_t)controller->written_count + MOST_AT_ONCE <= MAD_WRITTEN_MAX;
}

/**
 *
 */
mad_instant mad_written_next_end(const mad_controller *controller) {
    mad_instant next = {MAD_NEVER};
    for (uint8_t i = 0; i < controller->written_count; ++i) {
        next = mad_instant_earlier(
            next, mad_instant_after(controller->written[i].since, KEPT_FOR));
    }
    return next;
}

/**
 *
 */
uint16_t mad_written_read_host(const mad_controller *controller,
                               const mad_controller_world *world,
                               uint8_t address) {
    const mad_selection *selection = &controller->selection;
    mad_handle about = {};
    uint16_t input = 0;
    if (address == MAD_HOST_REG_ROUTE_APPLY) {
        return controller->applied.progress;
    }
    if (address == MAD_HOST_REG_SIZE_REQUEST) {
        about = source_of(controller, world, selection->route_dest,
                          selection->route_input);
    } else if (address == MAD_HOST_REG_ROUTE_SOURCE ||
               address == MAD_HOST_REG_DELAY_REQUEST ||
               address == MAD_HOST_REG_ALIGN_GROUP) {
        about = selection->route_dest;
        input = selection->route_input;
    }
    const uint8_t at = find(controller, HOST, address, about, input);
    if (at < controller->written_count) {
        return controller->written[at].value;
    }
    return address == MAD_HOST_REG_SIZE_REQUEST
               ? size_request_of(world, about)
               : mad_host_read(world, selection, address);
}

/**
 * @internal
 * The other bits of CONTROL are not for controllers, so they stay as they are.
 */
void mad_written_show(const mad_controller *controller,
                      const mad_command *command, mad_command_reply *reply) {
    const mad_handle none = {};
    for (uint8_t i = 0; i < reply->count; ++i) {
        const uint8_t address = (uint8_t)(command->address + 2 * i);
        const uint8_t at = find(controller, command->target, address, none, 0);
        if (at < controller->written_count) {
            const unsigned kept =
                address == MAD_REG_CONTROL ? ~(unsigned)MAD_CONTROL_ENABLE : 0U;
            reply->values[i] = (uint16_t)((reply->values[i] & kept) |
                                          controller->written[at].value);
        }
    }
}
