#include "card_setup.h"

#include <string.h>

#include "base/time_units.h"
#include "contract/rates.h"
#include "contract/registers.h"

/** How long a card may take to finish muting. */
static constexpr uint64_t MUTE_TIME = 20 * MAD_MS;

/** Nothing to do. */
static constexpr mad_card_task NO_TASK = {MAD_WORK_NONE, {MAD_NEVER}};

/**
 * Copies one value for each mixer input.
 *
 * @param to Where to copy them.
 * @param from The values.
 */
static void copy_inputs(uint16_t *to, const uint16_t *from) {
    for (size_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        to[i] = from[i];
    }
}

/**
 * Whether any mixer input has a different value.
 *
 * @param a The first values, one for each input.
 * @param b The second values.
 * @return Whether any differs.
 */
static bool inputs_differ(const uint16_t *a, const uint16_t *b) {
    for (size_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        if (a[i] != b[i]) {
            return true;
        }
    }
    return false;
}

/**
 * The bit of mad_card::unsure for a kind of write.
 *
 * @param work The kind.
 * @return The bit.
 */
static uint16_t bit_of(mad_card_work work) {
    return (uint16_t)(1U << (unsigned)work);
}

/**
 * Whether a card needs clocks.
 *
 * @param card The card.
 * @return Whether it does.
 */
static bool handles_audio(const mad_card *card) {
    return (card->identity.caps & MAD_CAPS_AUDIO) != 0;
}

/**
 * Whether a card is a mixer.
 *
 * @param card The card.
 * @return Whether it is.
 */
static bool is_mixer(const mad_card *card) {
    return (card->identity.caps & MAD_CAP_MIXER) != 0;
}

/**
 * Whether the system's sample rate suits the card and its bridge.
 *
 * @param card The card.
 * @return Whether it does.
 */
static bool can_use_rate(const mad_card *card) {
    const uint16_t card_rates =
        handles_audio(card) ? card->identity.rates : UINT16_MAX;
    return mad_rates_include(card->orders.bridge_rates & card_rates,
                             card->orders.rate);
}

/**
 * What RATE should hold. An audio card that can't use the system's rate is
 * given none.
 *
 * @param card The card.
 * @return The value.
 */
static uint16_t rate_for(const mad_card *card) {
    return handles_audio(card) && can_use_rate(card) ? card->orders.rate : 0;
}

/**
 * Whether RATE does not hold what it should.
 *
 * @param card The card.
 * @return Whether that is so.
 */
static bool rate_differs(const mad_card *card) {
    return card->registers.rate != rate_for(card) ||
           (card->unsure & bit_of(MAD_WORK_WRITE_RATE)) != 0;
}

/**
 * Whether the clocks are running and have to stop. RATE may only change while
 * they are stopped, and only starting them puts them in line with shared time.
 *
 * @param card The card.
 * @return Whether they do.
 */
static bool has_to_stop(const mad_card *card) {
    return card->clocks_on &&
           (rate_differs(card) || !can_use_rate(card) || card->is_misaligned);
}

/**
 * What the settings should be. As long as they are not known, the card keeps
 * what it has.
 *
 * @param card The card.
 * @return The settings.
 */
static const mad_card_settings *settings_for(const mad_card *card) {
    return mad_card_knows_settings(card) ? &card->own.values
                                         : &card->registers.settings;
}

/**
 * What CONTROL should hold.
 *
 * @param card The card.
 * @return The value.
 */
static uint16_t control_for(const mad_card *card) {
    if (!mad_card_knows_settings(card) || card->own.values.enable == 0 ||
        (handles_audio(card) && !can_use_rate(card))) {
        return MAD_CONTROL_MUTE;
    }
    const bool is_locked =
        card->clocks_on && (card->status & MAD_STATUS_CLOCK_LOCK) != 0;
    const bool is_heard = card->orders.audible && !has_to_stop(card) &&
                          (is_locked || !handles_audio(card));
    return is_heard ? MAD_CONTROL_ENABLE
                    : MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE;
}

/**
 * Whether any of CONTROL, the gains and MUTE does not hold what it should.
 *
 * @param card The card.
 * @return Whether that is so.
 */
static bool levels_differ(const mad_card *card) {
    const mad_card_settings *wanted = settings_for(card);
    const mad_card_settings *held = &card->registers.settings;
    return card->registers.control != control_for(card) ||
           held->gain_left != wanted->gain_left ||
           held->gain_right != wanted->gain_right ||
           held->mute != wanted->mute ||
           (card->unsure & bit_of(MAD_WORK_WRITE_LEVELS)) != 0;
}

/**
 * Finds the next thing that the sample rate and the clocks need.
 *
 * @param card The card.
 * @return What to do, and when.
 */
static mad_card_task next_clock_task(const mad_card *card) {
    mad_card_task task = NO_TASK;
    if (has_to_stop(card)) {
        const bool is_muted =
            (card->registers.control & MAD_CONTROL_MUTE) != 0 &&
            !card->muting &&
            (card->unsure & bit_of(MAD_WORK_WRITE_LEVELS)) == 0;
        task.work = is_muted ? MAD_WORK_STOP_CLOCKS : MAD_WORK_WRITE_LEVELS;
        task.from.ns = is_muted ? card->muted_at.ns + MUTE_TIME : 0;
    } else if (rate_differs(card)) {
        task.work = MAD_WORK_WRITE_RATE;
        task.from.ns = 0;
    } else if (!card->clocks_on && card->orders.may_start_clocks &&
               can_use_rate(card)) {
        task.work = MAD_WORK_START_CLOCKS;
        task.from.ns = 0;
    }
    return task;
}

/**
 * Finds the next thing that the settings need. CONTROL comes last, so that a
 * card is only heard once it has all of them.
 *
 * @param card The card.
 * @return What to do, or MAD_WORK_NONE.
 */
static mad_card_work next_settings_work(const mad_card *card) {
    const mad_card_settings *wanted = settings_for(card);
    const mad_card_settings *held = &card->registers.settings;
    if (is_mixer(card)) {
        if (inputs_differ(held->input_gain, wanted->input_gain) ||
            (card->unsure & bit_of(MAD_WORK_WRITE_INPUT_GAINS)) != 0) {
            return MAD_WORK_WRITE_INPUT_GAINS;
        }
        if (inputs_differ(held->input_pan, wanted->input_pan) ||
            (card->unsure & bit_of(MAD_WORK_WRITE_INPUT_PANS)) != 0) {
            return MAD_WORK_WRITE_INPUT_PANS;
        }
    }
    if (held->input_enable != wanted->input_enable ||
        (card->unsure & bit_of(MAD_WORK_WRITE_INPUT_ENABLE)) != 0) {
        return MAD_WORK_WRITE_INPUT_ENABLE;
    }
    return levels_differ(card) ? MAD_WORK_WRITE_LEVELS : MAD_WORK_NONE;
}

/**
 * Fills in the action for a write.
 *
 * @param action The action.
 * @param address The first register.
 * @param values What to write.
 * @param count How many registers, up to MAD_VALUES_MAX.
 */
static void put_write(mad_card_action *action, uint8_t address,
                      const uint16_t *values, uint8_t count) {
    action->kind = MAD_CARD_ACTION_WRITE;
    action->address = address;
    action->count = count;
    for (uint8_t i = 0; i < count; ++i) {
        action->values[i] = values[i];
    }
}

/**
 * Writes CONTROL, both gains and MUTE.
 *
 * @param card The card.
 * @param now The current time.
 * @param action Where to put the write.
 */
static void write_levels(mad_card *card, mad_instant now,
                         mad_card_action *action) {
    const mad_card_settings *wanted = settings_for(card);
    mad_card_registers *held = &card->registers;
    const uint16_t control = control_for(card);
    const uint16_t added = (uint16_t)(control & ~held->control);
    if ((added & MAD_CONTROL_MUTE) != 0) {
        card->muting = true;
    }
    if ((added & MAD_CONTROL_ENABLE) != 0) {
        card->lock_from = now;
    }
    held->control = control;
    held->settings.gain_left = wanted->gain_left;
    held->settings.gain_right = wanted->gain_right;
    held->settings.mute = wanted->mute;
    const uint16_t values[] = {control, wanted->gain_left, wanted->gain_right,
                               wanted->mute};
    put_write(action, MAD_REG_CONTROL, values, 4);
}

/**
 * Makes a new card's values its settings, once they have all been read.
 *
 * @param card The card.
 */
static void adopt_values(mad_card *card) {
    if (card->is_new && card->registers.complete) {
        card->is_new = false;
        mad_own_settings_fill_in(&card->own, card->identity.id,
                                 &card->registers.settings, true);
    }
}

/**
 *
 */
bool mad_card_is_supported(const mad_card *card) {
    return card->identity.contract >> 11 == MAD_CONTRACT_MAJOR;
}

/**
 *
 */
uint16_t mad_card_status(const mad_card *card) {
    const unsigned hidden = has_to_stop(card) ? MAD_STATUS_CLOCK_LOCK : 0U;
    return (uint16_t)(card->status & ~hidden);
}

/**
 *
 */
void mad_card_realign(mad_card *card) { card->is_misaligned = card->clocks_on; }

/**
 *
 */
bool mad_card_awaits_lock(const mad_card *card) {
    return handles_audio(card) && card->clocks_on &&
           (card->registers.control & MAD_CONTROL_ENABLE) != 0 &&
           (card->status & MAD_STATUS_CLOCK_LOCK) == 0;
}

/**
 *
 */
bool mad_card_knows_settings(const mad_card *card) {
    return card->own.known && card->identity.contract != 0 &&
           card->own.card_id == card->identity.id;
}

/**
 *
 */
bool mad_card_needs_settings(const mad_card *card) {
    return card->phase == MAD_CARD_RUNNING && mad_card_is_supported(card) &&
           !card->own.known && !card->is_new;
}

/**
 *
 */
void mad_card_restore(mad_card *card, const mad_card_settings *settings) {
    if (settings != nullptr) {
        mad_own_settings_fill_in(&card->own, card->identity.id, settings,
                                 false);
        return;
    }
    card->is_new = true;
    adopt_values(card);
}

/**
 *
 */
void mad_card_learn(mad_card *card, const uint16_t *values) {
    mad_card_registers *held = &card->registers;
    memset(held, 0, sizeof *held);
    held->control = values[MAD_REG_CONTROL / 2];
    held->rate = values[MAD_REG_RATE / 2];
    held->settings.gain_left = values[MAD_REG_GAIN_L / 2];
    held->settings.gain_right = values[MAD_REG_GAIN_R / 2];
    held->settings.mute = values[MAD_REG_MUTE / 2];
    held->settings.input_enable = values[MAD_REG_INPUT_ENABLE / 2];
    held->complete = !is_mixer(card);
    card->unsure = 0;
    // It has been muted since it restarted.
    card->muting = false;
    card->muted_at.ns = 0;
    adopt_values(card);
}

/**
 * @internal
 * If the card never carries it out, it is reset. All its settings are then
 * written again.
 */
void mad_card_expect_write(mad_card *card, const mad_transfer *transfer) {
    if (!is_mixer(card)) {
        return;
    }
    mad_own_settings_write(&card->own, transfer->address, transfer->values,
                           transfer->count);
    for (uint8_t i = 0; i < transfer->count; ++i) {
        const uint8_t address = (uint8_t)(transfer->address + 2 * i);
        uint16_t *held = mad_setting_at(&card->registers.settings, address);
        if (held != nullptr) {
            *held = transfer->values[i];
        }
    }
}

/**
 *
 */
mad_card_task mad_card_next_task(const mad_card *card) {
    if (card->phase != MAD_CARD_RUNNING || !mad_card_is_supported(card)) {
        return NO_TASK;
    }
    mad_card_task task = NO_TASK;
    if (!card->registers.complete) {
        task.work = MAD_WORK_READ_MIXER;
        task.from.ns = 0;
    } else {
        task = next_clock_task(card);
    }
    if (task.work == MAD_WORK_NONE) {
        task.work = next_settings_work(card);
        task.from.ns = task.work == MAD_WORK_NONE ? MAD_NEVER : 0;
    }
    if (task.from.ns < card->retry_at.ns) {
        task.from = card->retry_at;
    }
    return task;
}

/**
 *
 */
void mad_card_begin_task(mad_card *card, mad_instant now, mad_card_work work,
                         mad_card_action *action) {
    const mad_card_settings *wanted = settings_for(card);
    mad_card_registers *held = &card->registers;
    card->doing = work;
    switch (work) {
    case MAD_WORK_READ_MIXER:
        action->kind = MAD_CARD_ACTION_READ;
        action->address = MAD_REG_INPUT_GAIN_1;
        action->count = 2 * MAD_MIXER_INPUTS;
        break;
    case MAD_WORK_STOP_CLOCKS:
    case MAD_WORK_START_CLOCKS:
        card->doing = MAD_WORK_NONE;
        card->clocks_on = work == MAD_WORK_START_CLOCKS;
        card->is_misaligned = false;
        card->status = (uint16_t)(card->status & ~MAD_STATUS_CLOCK_LOCK);
        card->lock_from = now;
        action->kind = MAD_CARD_ACTION_CLOCKS;
        action->on = card->clocks_on;
        action->rate = card->orders.rate;
        break;
    case MAD_WORK_WRITE_RATE:
        card->status = (uint16_t)(card->status & ~MAD_STATUS_CLOCK_LOCK);
        held->rate = rate_for(card);
        put_write(action, MAD_REG_RATE, &held->rate, 1);
        break;
    case MAD_WORK_WRITE_INPUT_GAINS:
        copy_inputs(held->settings.input_gain, wanted->input_gain);
        put_write(action, MAD_REG_INPUT_GAIN_1, wanted->input_gain,
                  MAD_MIXER_INPUTS);
        break;
    case MAD_WORK_WRITE_INPUT_PANS:
        copy_inputs(held->settings.input_pan, wanted->input_pan);
        put_write(action, MAD_REG_INPUT_PAN_1, wanted->input_pan,
                  MAD_MIXER_INPUTS);
        break;
    case MAD_WORK_WRITE_INPUT_ENABLE:
        held->settings.input_enable = wanted->input_enable;
        put_write(action, MAD_REG_INPUT_ENABLE, &wanted->input_enable, 1);
        break;
    case MAD_WORK_WRITE_LEVELS:
        write_levels(card, now, action);
        break;
    case MAD_WORK_NONE:
    case MAD_WORK_READ:
    case MAD_WORK_CLEAR_FLAGS:
    case MAD_WORK_TRANSFER:
    case MAD_WORK_SHUT_DOWN:
        break;
    }
}

/**
 *
 */
void mad_card_finish_task(mad_card *card, mad_instant now, mad_card_work work,
                          const uint16_t *values) {
    card->unsure = (uint16_t)(card->unsure & ~bit_of(work));
    if (work == MAD_WORK_READ_MIXER) {
        mad_card_settings *held = &card->registers.settings;
        copy_inputs(held->input_gain, values);
        copy_inputs(held->input_pan, values + MAD_MIXER_INPUTS);
        card->registers.complete = true;
        adopt_values(card);
    } else if (work == MAD_WORK_WRITE_LEVELS && card->muting) {
        card->muting = false;
        card->muted_at = now;
    }
}
