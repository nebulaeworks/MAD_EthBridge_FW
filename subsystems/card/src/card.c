#include "card/card.h"

#include <stddef.h>
#include <string.h>

#include "base/time_units.h"
#include "card_setup.h"
#include "contract/registers.h"

/** How long a card is held in reset with its power on. */
static constexpr uint64_t RESET_TIME = 10 * MAD_MS;

/** How long a card may take to answer. */
static constexpr uint64_t ANSWER_LIMIT = 1 * MAD_SECOND;

/** How long a card may take to become READY. */
static constexpr uint64_t READY_LIMIT = 5 * MAD_SECOND;

/** How long a card may take to lock to its clocks. */
static constexpr uint64_t LOCK_LIMIT = 500 * MAD_MS;

/** How long a card may take to prepare for power-off. */
static constexpr uint64_t SHUTDOWN_LIMIT = 500 * MAD_MS;

/** How often to try a card that is starting, shutting down or locking to its
 * clocks. */
static constexpr uint64_t STARTING_INTERVAL = 10 * MAD_MS;

/** How often to try a card that has taken too long to answer or to lock. */
static constexpr uint64_t FAULTY_INTERVAL = 100 * MAD_MS;

/** How often to check a running card. The contract allows 2 s to notice
 * that something is wrong. */
static constexpr uint64_t RUNNING_INTERVAL = 500 * MAD_MS;

/** How soon to look at INT_FLAGS again if the card still holds INT_N low after
 * they were read. It may have raised more of them in the meantime. */
static constexpr uint64_t INTERRUPT_INTERVAL = 1 * MAD_MS;

/** How many times in a row a card may miss before it has stopped answering.
 * A single miss can be noise on the bus. */
static constexpr uint8_t MISSES = 3;

/** How soon to try again after a miss. */
static constexpr uint64_t RETRY_INTERVAL = 10 * MAD_MS;

/**
 * Sets or clears one fault.
 *
 * @param card The card.
 * @param fault Which fault.
 * @param active Whether the card has it.
 */
static void set_fault(mad_card *card, mad_fault fault, bool active) {
    const uint16_t bit = (uint16_t)(1U << (unsigned)fault);
    if (active) {
        card->faults |= bit;
    } else {
        card->faults = (uint16_t)(card->faults & ~bit);
    }
}

/**
 * Whether a card has one fault.
 *
 * @param card The card.
 * @param fault Which fault.
 * @return Whether it has.
 */
static bool has_fault(const mad_card *card, mad_fault fault) {
    return (card->faults & (1U << (unsigned)fault)) != 0;
}

/**
 * Whether a time limit that began at card->started has passed.
 *
 * @param card The card.
 * @param now The current time.
 * @param limit The time limit, in nanoseconds.
 * @return Whether it has passed.
 */
static bool overdue(const mad_card *card, mad_instant now, uint64_t limit) {
    return mad_instant_reached(mad_instant_after(card->started, limit), now);
}

/**
 * Goes back to waiting for the card to answer, with fresh time limits.
 *
 * @param card The card.
 * @param now The current time.
 */
static void identify(mad_card *card, mad_instant now) {
    card->phase = MAD_CARD_IDENTIFYING;
    card->started = now;
    card->next_step = now;
}

/**
 * When to look at the card again, if nothing else happens first.
 *
 * @param card The card.
 * @param now The current time.
 */
static void wait(mad_card *card, mad_instant now) {
    uint64_t interval = STARTING_INTERVAL;
    if (card->interrupting && card->phase >= MAD_CARD_STARTING) {
        interval = INTERRUPT_INTERVAL;
    } else if (card->phase == MAD_CARD_RUNNING && !mad_card_awaits_lock(card)) {
        interval = RUNNING_INTERVAL;
    } else if (has_fault(card, MAD_FAULT_NO_ANSWER) ||
               has_fault(card, MAD_FAULT_NO_CLOCK_LOCK)) {
        interval = FAULTY_INTERVAL;
    }
    card->next_step = mad_instant_after(now, interval);
}

/**
 * Forgets the settings of a card that has turned out to be a different one
 * from before. It must be new, because the bridge knew the other one.
 *
 * @param card The card, which has just been identified.
 */
static void notice_swap(mad_card *card) {
    if (card->own.known && card->own.card_id != card->identity.id) {
        mad_own_settings_forget(&card->own);
        card->is_new = true;
    }
}

/**
 * Reports a card that does not lock to its clocks in time.
 *
 * @param card The card.
 * @param now The current time.
 * @param was_locked Whether it was locked until now.
 */
static void check_lock(mad_card *card, mad_instant now, bool was_locked) {
    if (was_locked) {
        card->lock_from = now;
    }
    const bool is_late = mad_instant_reached(
        mad_instant_after(card->lock_from, LOCK_LIMIT), now);
    if (!mad_card_awaits_lock(card)) {
        set_fault(card, MAD_FAULT_NO_CLOCK_LOCK, false);
    } else if (is_late) {
        set_fault(card, MAD_FAULT_NO_CLOCK_LOCK, true);
    }
}

/**
 * Acts on the common registers, which the card has just returned.
 *
 * @param card The card.
 * @param now The current time.
 * @param values The registers, from address 0.
 */
static void take_registers(mad_card *card, mad_instant now,
                           const uint16_t *values) {
    const uint16_t flags = values[MAD_REG_INT_FLAGS / 2];
    const bool was_locked = (card->status & MAD_STATUS_CLOCK_LOCK) != 0;
    card->status = values[MAD_REG_STATUS / 2];
    const bool ready = (card->status & MAD_STATUS_READY) != 0;

    // A card can restart between two looks at its STATUS. The flag still
    // shows that it has become READY again.
    if (card->phase == MAD_CARD_RUNNING &&
        (!ready || (flags & MAD_INT_READY) != 0)) {
        identify(card, now);
    }
    if (card->phase == MAD_CARD_IDENTIFYING) {
        card->identity.id = values[MAD_REG_ID / 2];
        card->identity.contract = values[MAD_REG_CONTRACT / 2];
        card->identity.caps = values[MAD_REG_CAPS / 2];
        card->identity.rates = values[MAD_REG_RATES / 2];
        card->identity.input_count = values[MAD_REG_INPUT_COUNT / 2];
        card->restarts++;
        card->phase = MAD_CARD_STARTING;
        set_fault(card, MAD_FAULT_NO_ANSWER, false);
        set_fault(card, MAD_FAULT_VERSION, !mad_card_is_supported(card));
        notice_swap(card);
    }

    if (!ready) {
        if (overdue(card, now, READY_LIMIT)) {
            set_fault(card, MAD_FAULT_NOT_READY, true);
        }
    } else if (card->phase != MAD_CARD_RUNNING) {
        card->phase = MAD_CARD_RUNNING;
        set_fault(card, MAD_FAULT_NOT_READY, false);
        mad_card_learn(card, values);
    }
    check_lock(card, now, was_locked);
    card->flags_to_clear = flags;
    card->flags_enabled = values[MAD_REG_INT_ENABLE / 2];
    wait(card, now);
}

/**
 * Resets the card.
 *
 * @param card The card, which has power.
 * @param now The current time.
 */
static void reset(mad_card *card, mad_instant now) {
    card->missed = 0;
    card->status = 0;
    card->flags_to_clear = 0;
    card->retry_at.ns = 0;
    card->phase = MAD_CARD_POWERING;
    card->reset_due = true;
    card->next_step = now;
}

/**
 * Cuts the card's power, and forgets everything that depended on it.
 *
 * @param card The card.
 * @param phase What to go to: MAD_CARD_ABSENT or MAD_CARD_OFF.
 */
static void stop(mad_card *card, mad_card_phase phase) {
    card->phase = phase;
    card->next_step.ns = MAD_NEVER;
    card->power_off_due = card->powered;
    card->reset_due = false;
    card->missed = 0;
    card->retry_at.ns = 0;
    card->stale = card->doing != MAD_WORK_NONE;
    card->interrupting = false;
    card->flags_to_clear = 0;
    card->raised = 0;
    card->status = 0;
    card->faults = 0;
}

/**
 * Turns the card on or off if that has been ordered.
 *
 * @internal
 * A card that has not answered since it was reset is silent, and can't be told
 * to shut down. One that has begun to shut down has to finish, because only a
 * reset brings it back.
 *
 * @param card The card.
 * @param now The current time.
 */
static void follow_orders(mad_card *card, mad_instant now) {
    if (card->phase == MAD_CARD_SHUTTING_DOWN && card->doing == MAD_WORK_NONE &&
        overdue(card, now, SHUTDOWN_LIMIT)) {
        stop(card, MAD_CARD_OFF);
    }
    if (!card->orders.shut_down) {
        if (card->phase == MAD_CARD_OFF) {
            card->phase = MAD_CARD_POWERING;
            card->next_step = now;
        }
        return;
    }
    if (card->phase == MAD_CARD_POWERING ||
        card->phase == MAD_CARD_IDENTIFYING) {
        stop(card, MAD_CARD_OFF);
    } else if (card->phase == MAD_CARD_STARTING ||
               card->phase == MAD_CARD_RUNNING) {
        const unsigned enable =
            card->phase == MAD_CARD_RUNNING
                ? card->registers.control & (unsigned)MAD_CONTROL_ENABLE
                : 0U;
        card->registers.control =
            (uint16_t)(enable | MAD_CONTROL_MUTE | MAD_CONTROL_SHUTDOWN);
        card->phase = MAD_CARD_SHUTTING_DOWN;
        card->is_told = false;
        card->started = now;
        card->next_step = now;
        card->stale = card->doing != MAD_WORK_NONE;
        card->status = 0;
        card->faults = 0;
        card->flags_to_clear = 0;
    }
}

/**
 * When there is something to do for a card that is shutting down.
 *
 * @param card The card.
 * @return That time.
 */
static mad_instant next_shutdown_step(const mad_card *card) {
    const mad_instant never = {MAD_NEVER};
    return card->doing != MAD_WORK_NONE
               ? never
               : mad_instant_earlier(
                     card->next_step,
                     mad_instant_after(card->started, SHUTDOWN_LIMIT));
}

/**
 * Tells the card to shut down, or looks whether it has.
 *
 * @param card The card.
 * @param now The current time.
 * @param action Where to put what to do.
 * @return Whether there is anything to do yet.
 */
static bool go_on_shutting_down(mad_card *card, mad_instant now,
                                mad_card_action *action) {
    if (!mad_instant_reached(next_shutdown_step(card), now)) {
        return false;
    }
    if (card->is_told) {
        card->doing = MAD_WORK_READ;
        action->kind = MAD_CARD_ACTION_READ;
        action->address = MAD_REG_ID;
        action->count = MAD_COMMON_REGISTERS;
    } else {
        card->doing = MAD_WORK_SHUT_DOWN;
        action->kind = MAD_CARD_ACTION_WRITE;
        action->address = MAD_REG_CONTROL;
        action->count = 1;
        action->values[0] = card->registers.control;
    }
    return true;
}

/**
 * Takes the answer of a card that is shutting down.
 *
 * @param card The card.
 * @param now The current time.
 * @param work What it was asked to do.
 * @param values The registers from address 0, or nullptr if it has not returned
 * any.
 */
static void take_shutdown_answer(mad_card *card, mad_instant now,
                                 mad_card_work work, const uint16_t *values) {
    card->next_step = mad_instant_after(now, STARTING_INTERVAL);
    if (work == MAD_WORK_READ && values != nullptr &&
        (values[MAD_REG_STATUS / 2] & MAD_STATUS_SHUTDOWN_OK) != 0) {
        stop(card, MAD_CARD_OFF);
    }
}

/**
 * Notes that the card has not answered.
 *
 * @param card The card.
 * @param now The current time.
 */
static void miss(mad_card *card, mad_instant now) {
    if (card->phase == MAD_CARD_IDENTIFYING) {
        if (overdue(card, now, ANSWER_LIMIT)) {
            set_fault(card, MAD_FAULT_NO_ANSWER, true);
        }
        wait(card, now);
        return;
    }
    if (++card->missed < MISSES) {
        card->retry_at = mad_instant_after(now, RETRY_INTERVAL);
        card->next_step = card->retry_at;
        return;
    }
    set_fault(card, MAD_FAULT_NO_ANSWER, true);
    reset(card, now);
}

/**
 * Takes the next step in powering or resetting the card.
 *
 * @param card The card.
 * @param now The current time.
 * @param action Where to put it.
 */
static void power_up(mad_card *card, mad_instant now, mad_card_action *action) {
    if (!card->powered) {
        card->powered = true;
        card->clocks_on = false;
        card->next_step = mad_instant_after(now, RESET_TIME);
        action->kind = MAD_CARD_ACTION_POWER;
        action->on = true;
        return;
    }
    action->kind = MAD_CARD_ACTION_RESET;
    action->on = card->reset_due;
    if (card->reset_due) {
        card->reset_due = false;
        card->next_step = mad_instant_after(now, RESET_TIME);
    } else {
        identify(card, now);
    }
}

/**
 * Finds the next thing to do for a card that has been released from reset.
 *
 * @internal
 * A transfer waits for its turn, so that a controller that always has another
 * one can't keep the bridge from looking at STATUS.
 *
 * @param card The card.
 * @return What to do, and when.
 */
static mad_card_task next_task(const mad_card *card) {
    mad_card_task task = {MAD_WORK_NONE, {MAD_NEVER}};
    if (card->doing != MAD_WORK_NONE) {
        // It may be meant for an earlier card, but it needs the bus as well.
        return task;
    }
    if (card->flags_to_clear != 0) {
        task.work = MAD_WORK_CLEAR_FLAGS;
        task.from = card->retry_at;
        return task;
    }
    task = mad_card_next_task(card);
    if (task.work == MAD_WORK_NONE && card->phase == MAD_CARD_RUNNING &&
        card->transfer_stage == MAD_TRANSFER_WAITING) {
        const bool is_retry = card->transfer_from.ns < card->retry_at.ns;
        task.work = MAD_WORK_TRANSFER;
        task.from = is_retry ? card->retry_at : card->transfer_from;
    }
    if (card->next_step.ns < task.from.ns) {
        task.work = MAD_WORK_READ;
        task.from = card->next_step;
    }
    return task;
}

/**
 * Looks at STATUS soon if the card has begun to lock to its clocks.
 *
 * @param card The card.
 * @param now The current time.
 */
static void look_for_lock(mad_card *card, mad_instant now) {
    if (mad_card_awaits_lock(card)) {
        card->next_step = mad_instant_earlier(
            card->next_step, mad_instant_after(now, STARTING_INTERVAL));
    }
}

/**
 * Begins the read or write that someone else has asked for.
 *
 * @param card The card.
 * @param action Where to put it.
 */
static void begin_transfer(mad_card *card, mad_card_action *action) {
    const mad_transfer *transfer = &card->transfer;
    card->doing = MAD_WORK_TRANSFER;
    action->kind =
        transfer->is_write ? MAD_CARD_ACTION_WRITE : MAD_CARD_ACTION_READ;
    action->address = transfer->address;
    action->count = transfer->count;
    if (transfer->is_write) {
        mad_card_expect_write(card, transfer);
        for (uint8_t i = 0; i < transfer->count; ++i) {
            action->values[i] = transfer->values[i];
        }
    }
}

/**
 * Notes that the card has carried that out.
 *
 * @param card The card.
 * @param values The registers that were read, if any.
 */
static void finish_transfer(mad_card *card, const uint16_t *values) {
    mad_transfer *transfer = &card->transfer;
    if (card->transfer_stage != MAD_TRANSFER_WAITING) {
        return;
    }
    card->transfer_stage = MAD_TRANSFER_DONE;
    for (uint8_t i = 0; !transfer->is_write && i < transfer->count; ++i) {
        transfer->values[i] = values[i];
    }
}

/**
 *
 */
void mad_card_start(mad_card *card, uint16_t restarts) {
    memset(card, 0, sizeof *card);
    card->phase = MAD_CARD_ABSENT;
    card->next_step.ns = MAD_NEVER;
    card->restarts = restarts;
}

/**
 *
 */
void mad_card_set_present(mad_card *card, mad_instant now, bool present) {
    if (present == (card->phase != MAD_CARD_ABSENT)) {
        return;
    }
    if (present) {
        card->phase = MAD_CARD_POWERING;
        card->next_step = now;
        return;
    }
    const mad_card_identity unknown = {};
    stop(card, MAD_CARD_ABSENT);
    card->identity = unknown;
    card->is_new = false;
    if (!card->own.known) {
        // What was written was meant for this card, not for the next one.
        mad_own_settings_forget(&card->own);
    }
}

/**
 *
 */
void mad_card_start_again(mad_card *card, mad_instant now) {
    if (card->phase == MAD_CARD_ABSENT) {
        return;
    }
    mad_own_settings_forget(&card->own);
    card->is_new = true;
    if (card->phase >= MAD_CARD_POWERING) {
        card->stale = card->doing != MAD_WORK_NONE;
        reset(card, now);
    }
}

/**
 *
 */
bool mad_card_poll(mad_card *card, mad_instant now, mad_card_action *action) {
    follow_orders(card, now);
    if (card->power_off_due) {
        card->power_off_due = false;
        card->powered = false;
        card->clocks_on = false;
        action->kind = MAD_CARD_ACTION_POWER;
        action->on = false;
        return true;
    }
    if (card->phase == MAD_CARD_ABSENT || card->phase == MAD_CARD_OFF) {
        return false;
    }
    if (card->phase == MAD_CARD_SHUTTING_DOWN) {
        return go_on_shutting_down(card, now, action);
    }
    if (card->phase == MAD_CARD_POWERING) {
        if (!mad_instant_reached(card->next_step, now)) {
            return false;
        }
        power_up(card, now, action);
        return true;
    }

    const mad_card_task task = next_task(card);
    if (!mad_instant_reached(task.from, now)) {
        return false;
    }
    if (task.work == MAD_WORK_CLEAR_FLAGS) {
        card->doing = task.work;
        action->kind = MAD_CARD_ACTION_WRITE;
        action->address = MAD_REG_INT_FLAGS;
        action->count = 1;
        action->values[0] = card->flags_to_clear;
    } else if (task.work == MAD_WORK_READ) {
        card->doing = task.work;
        card->next_step.ns = MAD_NEVER;
        action->kind = MAD_CARD_ACTION_READ;
        action->address = MAD_REG_ID;
        action->count = MAD_COMMON_REGISTERS;
    } else if (task.work == MAD_WORK_TRANSFER) {
        begin_transfer(card, action);
    } else {
        mad_card_begin_task(card, now, task.work, action);
        look_for_lock(card, now);
    }
    return true;
}

/**
 *
 */
void mad_card_done(mad_card *card, mad_instant now, bool answered,
                   const uint16_t *values) {
    const mad_card_work work = card->doing;
    if (work == MAD_WORK_NONE) {
        return;
    }
    card->doing = MAD_WORK_NONE;
    if (card->stale) {
        card->stale = false;
        return;
    }
    if (card->phase == MAD_CARD_SHUTTING_DOWN) {
        card->is_told |= answered;
        take_shutdown_answer(card, now, work, answered ? values : nullptr);
        return;
    }

    if (!answered) {
        card->unsure |= (uint16_t)(1U << (unsigned)work);
        miss(card, now);
        return;
    }
    card->missed = 0;
    if (work == MAD_WORK_READ) {
        take_registers(card, now, values);
    } else if (work == MAD_WORK_CLEAR_FLAGS) {
        card->raised |= card->flags_to_clear & card->flags_enabled;
        card->flags_to_clear = 0;
        wait(card, now);
    } else if (work == MAD_WORK_TRANSFER) {
        finish_transfer(card, values);
    } else {
        mad_card_finish_task(card, now, work, values);
        look_for_lock(card, now);
    }
}

/**
 *
 */
void mad_card_set_orders(mad_card *card, const mad_card_orders *orders) {
    card->orders = *orders;
}

/**
 *
 */
void mad_card_set_interrupt(mad_card *card, mad_instant now, bool low) {
    const bool is_released = card->phase > MAD_CARD_POWERING;
    if (low && !card->interrupting && is_released) {
        card->next_step = mad_instant_earlier(card->next_step, now);
    }
    card->interrupting = low;
}

/**
 *
 */
uint16_t mad_card_take_interrupts(mad_card *card, uint16_t mask) {
    const uint16_t taken = card->raised & mask;
    card->raised = (uint16_t)(card->raised & ~mask);
    return taken;
}

/**
 *
 */
void mad_card_ask(mad_card *card, mad_instant now,
                  const mad_transfer *transfer) {
    card->transfer = *transfer;
    card->transfer_stage = MAD_TRANSFER_WAITING;
    card->transfer_from = now;
}

/**
 * @internal
 * A card that has restarted may not hold any more what the transfer was about,
 * so it is not carried out later.
 */
mad_transfer_stage mad_card_take_transfer(mad_card *card,
                                          mad_transfer_user user) {
    if (card->transfer.user != user) {
        return MAD_TRANSFER_NONE;
    }
    if (card->transfer_stage == MAD_TRANSFER_WAITING &&
        card->phase != MAD_CARD_RUNNING) {
        card->transfer_stage = MAD_TRANSFER_FAILED;
    }
    const mad_transfer_stage stage = card->transfer_stage;
    if (stage != MAD_TRANSFER_WAITING) {
        card->transfer_stage = MAD_TRANSFER_NONE;
    }
    return stage;
}

/**
 * @internal
 * The bridge restarts the card with RESET_N, which also works if it hangs. The
 * card gets its settings back afterwards, including what was written along with
 * RESET.
 */
void mad_card_write(mad_card *card, uint8_t address, const uint16_t *values,
                    uint8_t count) {
    mad_own_settings_write(&card->own, address, values, count);
    const bool has_control =
        address <= MAD_REG_CONTROL && address + 2 * count > MAD_REG_CONTROL;
    if (has_control && card->phase == MAD_CARD_RUNNING &&
        (values[(MAD_REG_CONTROL - address) / 2] & MAD_CONTROL_RESET) != 0) {
        const mad_instant at_once = {};
        card->stale = card->doing != MAD_WORK_NONE;
        reset(card, at_once);
    }
}

/**
 *
 */
mad_instant mad_card_next_poll(const mad_card *card) {
    const mad_instant at_once = {};
    if (card->power_off_due) {
        return at_once;
    }
    if (card->phase == MAD_CARD_SHUTTING_DOWN) {
        return next_shutdown_step(card);
    }
    return card->phase > MAD_CARD_POWERING ? next_task(card).from
                                           : card->next_step;
}
