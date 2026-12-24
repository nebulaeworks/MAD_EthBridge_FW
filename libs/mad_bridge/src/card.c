#include "mad_bridge/card.h"

#include <stddef.h>
#include <string.h>

#include "card_setup.h"
#include "mad_bridge/registers.h"
#include "time_units.h"

/** How long a card is held in reset with its power on. */
static constexpr uint64_t RESET_TIME = 10 * MAD_MS;

/** How long a card may take to answer. */
static constexpr uint64_t ANSWER_LIMIT = 1 * MAD_SECOND;

/** How long a card may take to become READY. */
static constexpr uint64_t READY_LIMIT = 5 * MAD_SECOND;

/** How long a card may take to lock to its clocks. */
static constexpr uint64_t LOCK_LIMIT = 500 * MAD_MS;

/** How often to try a card that is starting, or locking to its clocks. */
static constexpr uint64_t STARTING_INTERVAL = 10 * MAD_MS;

/** How often to try a card that has taken too long to answer or to lock. */
static constexpr uint64_t FAULTY_INTERVAL = 100 * MAD_MS;

/** How often to check a running card. The contract allows 2 s to notice
 * that something is wrong. */
static constexpr uint64_t RUNNING_INTERVAL = 500 * MAD_MS;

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
    if (card->phase == MAD_CARD_RUNNING && !mad_card_awaits_lock(card)) {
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
        mad_settings_forget(&card->own);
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
static void power_up(mad_card *card, mad_instant now, mad_action *action) {
    if (!card->powered) {
        card->powered = true;
        card->clocks_on = false;
        card->next_step = mad_instant_after(now, RESET_TIME);
        action->kind = MAD_ACTION_CARD_POWER;
        action->on = true;
        return;
    }
    action->kind = MAD_ACTION_CARD_RESET;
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
    card->phase = MAD_CARD_ABSENT;
    card->next_step.ns = MAD_NEVER;
    card->power_off_due = card->powered;
    card->reset_due = false;
    card->missed = 0;
    card->retry_at.ns = 0;
    card->stale = card->doing != MAD_WORK_NONE;
    card->flags_to_clear = 0;
    card->identity = unknown;
    card->status = 0;
    card->faults = 0;
    card->is_new = false;
    if (!card->own.known) {
        // What was written was meant for this card, not for the next one.
        mad_settings_forget(&card->own);
    }
}

/**
 *
 */
bool mad_card_poll(mad_card *card, mad_instant now, mad_action *action) {
    if (card->power_off_due) {
        card->power_off_due = false;
        card->powered = false;
        card->clocks_on = false;
        action->kind = MAD_ACTION_CARD_POWER;
        action->on = false;
        return true;
    }
    if (card->phase == MAD_CARD_ABSENT) {
        return false;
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
        action->kind = MAD_ACTION_CARD_WRITE;
        action->address = MAD_REG_INT_FLAGS;
        action->count = 1;
        action->values[0] = card->flags_to_clear;
    } else if (task.work == MAD_WORK_READ) {
        card->doing = task.work;
        card->next_step.ns = MAD_NEVER;
        action->kind = MAD_ACTION_CARD_READ;
        action->address = MAD_REG_ID;
        action->count = MAD_COMMON_REGISTERS;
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

    if (!answered) {
        card->unsure |= (uint16_t)(1U << (unsigned)work);
        miss(card, now);
        return;
    }
    card->missed = 0;
    if (work == MAD_WORK_READ) {
        take_registers(card, now, values);
    } else if (work == MAD_WORK_CLEAR_FLAGS) {
        card->flags_to_clear = 0;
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
void mad_card_write(mad_card *card, uint8_t address, const uint16_t *values,
                    uint8_t count) {
    mad_settings_write(&card->own, address, values, count);
}

/**
 *
 */
mad_instant mad_card_next_poll(const mad_card *card) {
    const mad_instant at_once = {};
    if (card->power_off_due) {
        return at_once;
    }
    const bool is_released =
        card->phase != MAD_CARD_ABSENT && card->phase != MAD_CARD_POWERING;
    return is_released ? next_task(card).from : card->next_step;
}
