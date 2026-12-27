#include <string.h>

#include "contract/registers.h"
#include "internal.h"

/** Bits of INT_ENABLE that the bridge relies on. */
static constexpr uint16_t KEPT_INTERRUPTS = MAD_INT_READY | MAD_INT_MAILBOX;

/**
 * Tells whoever has sent a command how it went.
 *
 * @param bridge The bridge.
 * @param asker Who has sent it.
 * @param reply How it went.
 */
static void finish(mad_bridge *bridge, mad_asker asker,
                   const mad_command_reply *reply) {
    if (asker.record != MAD_OWN_CONTROLLER) {
        mad_requests_reply(&bridge->requests, asker.record, reply);
        return;
    }
    mad_controller_take_reply(&bridge->controller, reply);
}

/**
 * Has a command wait for the card.
 *
 * @internal
 * If there is no room, the command is forgotten, as if it had been lost. Its
 * sender then repeats it.
 *
 * @param bridge The bridge.
 * @param asker Who has sent it.
 * @param command The command.
 */
static void add_job(mad_bridge *bridge, mad_asker asker,
                    const mad_command *command) {
    mad_card_jobs *queue = &bridge->card_jobs;
    const bool is_own = asker.record == MAD_OWN_CONTROLLER;
    if (queue->count >= (is_own ? MAD_JOBS_MAX : MAD_JOBS_MAX - 1)) {
        if (!is_own) {
            mad_requests_forget(&bridge->requests, asker.record);
        }
        return;
    }
    mad_card_job *job = &queue->jobs[queue->count++];
    memset(job, 0, sizeof *job);
    job->asker = asker;
    job->transfer.user = MAD_USER_COMMANDS;
    job->transfer.is_write = command->opcode == MAD_OPCODE_WRITE;
    job->transfer.address = command->address;
    job->transfer.count = command->count;
    for (uint8_t i = 0; i < command->count; ++i) {
        const bool is_enable = command->address + 2 * i == MAD_REG_INT_ENABLE;
        job->transfer.values[i] =
            (uint16_t)(command->values[i] | (is_enable ? KEPT_INTERRUPTS : 0));
    }
}

/**
 * Carries out a command on the bridge's own card.
 *
 * @param bridge The bridge.
 * @param asker Who has sent it.
 * @param command The command, which may be carried out.
 * @param use What it writes.
 * @return How it went, if that is known already.
 */
static mad_progress use_own_card(mad_bridge *bridge, mad_asker asker,
                                 const mad_command *command,
                                 const mad_write_use *use) {
    const mad_progress waiting = {.is_pending = true};
    const mad_progress success = {.result = MAD_RESULT_SUCCESS};
    const mad_progress no_answer = {.result = MAD_RESULT_NO_ANSWER};
    mad_card *card = &bridge->card;
    const bool is_write = command->opcode == MAD_OPCODE_WRITE;
    if (is_write && !use->needs_transfer) {
        mad_card_write(card, command->address, command->values, command->count);
        return success;
    }
    if (card->phase != MAD_CARD_RUNNING) {
        return no_answer;
    }
    add_job(bridge, asker, command);
    return waiting;
}

/**
 * Finds out who has to carry out a command for a card, and has it done if that
 * is this bridge.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param asker Who has sent it.
 * @param source The bridge that it comes from.
 * @param command The command.
 * @return How it went, if that is known already.
 */
static mad_progress use_card(mad_bridge *bridge, mad_instant now,
                             mad_asker asker, mad_bridge_id source,
                             const mad_command *command) {
    const mad_progress no_answer = {.result = MAD_RESULT_NO_ANSWER};
    const mad_progress unknown = {.result = MAD_RESULT_UNKNOWN_TARGET};
    const mad_progress refused = {.result = MAD_RESULT_REFUSED};
    const mad_state_card *entry =
        mad_state_find_handle(mad_store_held(&bridge->store), command->target);
    if (entry == nullptr) {
        return unknown;
    }
    const mad_write_use use = mad_write_examine(command, entry->card.caps);
    if (use.is_refused) {
        return refused;
    }
    // The coordinator's own controller is not the coordinator.
    const bool is_own = asker.record == MAD_OWN_CONTROLLER;
    const bool is_order =
        !is_own && mad_same_bridge(source, mad_follower_follows(
                                               &bridge->coordination.follower));
    if (use.needs_coordinator && !is_order) {
        if (!is_own && command->controller.value == 0) {
            // For a moment, there can be two coordinators. An order from the
            // other one is not a user's choice.
            return no_answer;
        }
        const mad_progress done = {
            .result = mad_bridge_write_card(bridge, now, entry, command)};
        return done;
    }
    const mad_card_identity *own = &bridge->card.identity;
    if (!mad_same_bridge(entry->bridge, bridge->config.id)) {
        return unknown;
    }
    if (own->contract == 0) {
        return no_answer;
    }
    return entry->card.id == own->id
               ? use_own_card(bridge, asker, command, &use)
               : unknown;
}

/**
 * Carries out a command for the Host.
 *
 * @internal
 * What a Host register reads depends on the controller, so each bridge reads
 * them for its own.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param command The command.
 * @return How it went.
 */
static mad_progress use_host(mad_bridge *bridge, mad_instant now,
                             const mad_command *command) {
    const mad_progress refused = {.result = MAD_RESULT_REFUSED};
    if (command->opcode != MAD_OPCODE_WRITE ||
        !mad_write_is_in_range(command)) {
        return refused;
    }
    const mad_progress done = {.result =
                                   mad_bridge_write_host(bridge, now, command)};
    return done;
}

/**
 *
 */
void mad_card_jobs_carry_out(mad_bridge *bridge, mad_instant now,
                             mad_asker asker, mad_bridge_id source,
                             const mad_command *command) {
    const mad_progress progress =
        command->target.value == MAD_HOST_HANDLE
            ? use_host(bridge, now, command)
            : use_card(bridge, now, asker, source, command);
    if (!progress.is_pending) {
        const mad_command_reply reply = {.result = progress.result};
        finish(bridge, asker, &reply);
    }
}

/**
 * Replies to the first command that waits for the card, and takes it off the
 * list.
 *
 * @param bridge The bridge.
 * @param is_done Whether the card has carried it out.
 */
static void finish_job(mad_bridge *bridge, bool is_done) {
    mad_card_jobs *queue = &bridge->card_jobs;
    const mad_transfer *transfer = &bridge->card.transfer;
    mad_command_reply reply = {.result = MAD_RESULT_NO_ANSWER};
    if (is_done) {
        reply.result = MAD_RESULT_SUCCESS;
        reply.count = transfer->is_write ? 0 : transfer->count;
    }
    for (uint8_t i = 0; i < reply.count; ++i) {
        reply.values[i] = transfer->values[i];
    }
    finish(bridge, queue->jobs[0].asker, &reply);
    queue->is_begun = false;
    --queue->count;
    for (uint8_t i = 0; i < queue->count; ++i) {
        queue->jobs[i] = queue->jobs[i + 1];
    }
}

/**
 * @internal
 * If the card stops, every command fails at once, so that none of them reaches
 * another card that is plugged in next.
 */
void mad_card_jobs_finish(mad_bridge *bridge) {
    const mad_card_jobs *queue = &bridge->card_jobs;
    mad_card *card = &bridge->card;
    const mad_transfer_stage stage =
        mad_card_take_transfer(card, MAD_USER_COMMANDS);
    if (stage == MAD_TRANSFER_DONE || stage == MAD_TRANSFER_FAILED) {
        finish_job(bridge, stage == MAD_TRANSFER_DONE);
    }
    while (queue->count > 0 && card->phase != MAD_CARD_RUNNING) {
        finish_job(bridge, false);
    }
}

/**
 *
 */
void mad_card_jobs_serve_controller(mad_bridge *bridge, mad_instant now) {
    const mad_asker asker = {MAD_OWN_CONTROLLER};
    const mad_command *command = nullptr;
    do {
        const mad_controller_world world =
            mad_bridge_controller_world(bridge, now);
        command = mad_controller_poll(&bridge->controller, &world);
        if (command != nullptr) {
            mad_card_jobs_carry_out(bridge, now, asker, bridge->config.id,
                                    command);
        }
    } while (command != nullptr);
}

/**
 *
 */
void mad_card_jobs_begin(mad_bridge *bridge, mad_instant now) {
    mad_card_jobs *queue = &bridge->card_jobs;
    mad_card *card = &bridge->card;
    if (queue->count > 0 && !queue->is_begun &&
        card->transfer_stage == MAD_TRANSFER_NONE) {
        queue->is_begun = true;
        mad_card_ask(card, now, &queue->jobs[0].transfer);
    }
}
