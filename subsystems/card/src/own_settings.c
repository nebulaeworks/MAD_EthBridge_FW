#include "card/own_settings.h"

#include <string.h>

#include "contract/registers.h"

/** The address after the last register that holds a setting. */
static constexpr uint8_t SETTINGS_END =
    MAD_REG_INPUT_PAN_1 + 2 * MAD_MIXER_INPUTS;

/**
 * The bit that stands for a register.
 *
 * @param address The register's address, below SETTINGS_END.
 * @return The bit.
 */
static uint64_t bit_of(uint8_t address) {
    return UINT64_C(1) << (unsigned)(address / 2);
}

/**
 * Whether changing a register means that a card's settings are no longer
 * untouched. The coordinator writes the other two to every card.
 *
 * @param address The register's address, which holds a setting.
 * @return Whether it does.
 */
static bool is_personal(uint8_t address) {
    return address != MAD_REG_CONTROL && address != MAD_REG_INPUT_ENABLE;
}

/**
 *
 */
uint16_t *mad_setting_at(mad_card_settings *settings, uint8_t address) {
    if (address % 2 != 0) {
        return nullptr;
    }
    switch (address) {
    case MAD_REG_CONTROL:
        return &settings->enable;
    case MAD_REG_GAIN_L:
        return &settings->gain_left;
    case MAD_REG_GAIN_R:
        return &settings->gain_right;
    case MAD_REG_MUTE:
        return &settings->mute;
    case MAD_REG_INPUT_ENABLE:
        return &settings->input_enable;
    default:
        break;
    }
    if (address >= MAD_REG_INPUT_PAN_1 && address < SETTINGS_END) {
        return &settings->input_pan[(address - MAD_REG_INPUT_PAN_1) / 2];
    }
    if (address >= MAD_REG_INPUT_GAIN_1 && address < MAD_REG_INPUT_PAN_1) {
        return &settings->input_gain[(address - MAD_REG_INPUT_GAIN_1) / 2];
    }
    return nullptr;
}

/**
 *
 */
void mad_own_settings_write(mad_own_settings *own, uint8_t address,
                            const uint16_t *values, uint8_t count) {
    for (uint8_t i = 0; i < count; ++i) {
        const uint8_t at = (uint8_t)(address + 2 * i);
        uint16_t *setting = mad_setting_at(&own->values, at);
        if (setting == nullptr) {
            continue;
        }
        *setting =
            at == MAD_REG_CONTROL ? values[i] & MAD_CONTROL_ENABLE : values[i];
        if (!own->known) {
            own->written |= bit_of(at);
        } else if (is_personal(at)) {
            own->untouched = false;
        }
    }
}

/**
 *
 */
void mad_own_settings_fill_in(mad_own_settings *own, uint16_t card_id,
                              const mad_card_settings *values, bool is_new) {
    mad_card_settings filled = *values;
    own->untouched = is_new;
    for (uint8_t at = 0; at < SETTINGS_END; at += 2) {
        uint16_t *setting = mad_setting_at(&filled, at);
        if (setting != nullptr && (own->written & bit_of(at)) != 0) {
            *setting = *mad_setting_at(&own->values, at);
            own->untouched = own->untouched && !is_personal(at);
        }
    }
    own->values = filled;
    own->card_id = card_id;
    own->known = true;
    own->written = 0;
}

/**
 *
 */
void mad_own_settings_forget(mad_own_settings *own) {
    memset(own, 0, sizeof *own);
}
