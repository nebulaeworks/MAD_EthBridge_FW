#include "mad_bridge/card.h"

#include <stddef.h>
#include <string.h>

#include "mad_bridge/registers.h"
#include "time_units.h"

/** How long a card is held in reset with its power on. */
static constexpr uint64_t RESET_TIME = 10 * MAD_MS;

/** How long a card may take to answer. */
static constexpr uint64_t ANSWER_LIMIT = 1 * MAD_SECOND;

/** How long a card may take to become READY. */
static constexpr uint64_t READY_LIMIT = 5 * MAD_SECOND;

/** How often to try a card that is starting. */
static constexpr uint64_t STARTING_INTERVAL = 10 * MAD_MS;

/** How often to try a card that has taken too long to answer. */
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
    if (card->phase == MAD_CARD_RUNNING) {
        interval = RUNNING_INTERVAL;
    } else if ((card->faults & (1U << MAD_FAULT_NO_ANSWER)) != 0) {
        interval = FAULTY_INTERVAL;
    }
    card->next_step = mad_instant_after(now, interval);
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
        set_fault(card, MAD_FAULT_VERSION,
                  card->identity.contract >> 11 != MAD_CONTRACT_MAJOR);
    }

    if (ready) {
        card->phase = MAD_CARD_RUNNING;
        set_fault(card, MAD_FAULT_NOT_READY, false);
    } else if (overdue(card, now, READY_LIMIT)) {
        set_fault(card, MAD_FAULT_NOT_READY, true);
    }
    card->flags_to_clear = flags;
    wait(card, now);
    if (flags != 0) {
        card->next_step = now;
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
        card->next_step = mad_instant_after(now, RETRY_INTERVAL);
        return;
    }
    set_fault(card, MAD_FAULT_NO_ANSWER, true);
    card->missed = 0;
    card->status = 0;
    card->flags_to_clear = 0;
    card->phase = MAD_CARD_POWERING;
    card->reset_due = true;
    card->next_step = now;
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
    card->stale = card->busy;
    card->flags_to_clear = 0;
    card->identity = unknown;
    card->status = 0;
    card->faults = 0;
}

/**
 *
 */
bool mad_card_poll(mad_card *card, mad_instant now, mad_action *action) {
    if (card->power_off_due) {
        card->power_off_due = false;
        card->powered = false;
        action->kind = MAD_ACTION_CARD_POWER;
        action->on = false;
        return true;
    }
    if (!mad_instant_reached(card->next_step, now)) {
        return false;
    }

    switch (card->phase) {
    case MAD_CARD_ABSENT:
        break;
    case MAD_CARD_POWERING:
        if (!card->powered) {
            card->powered = true;
            card->next_step = mad_instant_after(now, RESET_TIME);
            action->kind = MAD_ACTION_CARD_POWER;
            action->on = true;
            return true;
        }
        if (card->reset_due) {
            card->reset_due = false;
            card->next_step = mad_instant_after(now, RESET_TIME);
            action->kind = MAD_ACTION_CARD_RESET;
            action->on = true;
            return true;
        }
        identify(card, now);
        action->kind = MAD_ACTION_CARD_RESET;
        action->on = false;
        return true;
    case MAD_CARD_IDENTIFYING:
    case MAD_CARD_STARTING:
    case MAD_CARD_RUNNING:
        if (card->busy) {
            // Something meant for an earlier card is still finishing.
            card->next_step.ns = MAD_NEVER;
            return false;
        }
        card->busy = true;
        card->next_step.ns = MAD_NEVER;
        if (card->flags_to_clear != 0) {
            action->kind = MAD_ACTION_CARD_WRITE;
            action->address = MAD_REG_INT_FLAGS;
            action->value = card->flags_to_clear;
        } else {
            action->kind = MAD_ACTION_CARD_READ;
            action->address = MAD_REG_ID;
            action->count = MAD_COMMON_REGISTERS;
        }
        return true;
    }
    return false;
}

/**
 *
 */
void mad_card_done(mad_card *card, mad_instant now, bool answered,
                   const uint16_t *values) {
    if (!card->busy) {
        return;
    }
    card->busy = false;
    if (card->stale) {
        card->stale = false;
        if (card->phase == MAD_CARD_IDENTIFYING) {
            card->next_step = now;
        }
        return;
    }

    if (!answered) {
        miss(card, now);
        return;
    }
    card->missed = 0;
    if (card->flags_to_clear != 0) {
        card->flags_to_clear = 0;
        wait(card, now);
    } else {
        take_registers(card, now, values);
    }
}

/**
 *
 */
mad_instant mad_card_next_poll(const mad_card *card) {
    const mad_instant at_once = {};
    return card->power_off_due ? at_once : card->next_step;
}
