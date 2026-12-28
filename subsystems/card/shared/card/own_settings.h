/**
 * @file
 * The settings of a bridge's own card: what they are, whether the bridge still
 * knows them, and which of them belong to which register. Section 7 of the
 * transport specification has the rules.
 */

#pragma once

#include <stdint.h>

#include "contract/card_registers.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a bridge knows about its card's settings.
 */
typedef struct mad_own_settings {
    /** Whether it knows them. If not, only those that have been written since
     * the bridge started count. */
    bool known;

    /** Whether they are as the card came, apart from what the coordinator has
     * decided. */
    bool untouched;

    /** The ID of the card that they belong to. */
    uint16_t card_id;

    /** One bit for each setting that has been written while the rest were not
     * known. */
    uint64_t written;

    /** The settings. */
    mad_card_settings values;
} mad_own_settings;

/**
 * Finds the setting that a card register holds.
 *
 * @param settings The settings.
 * @param address The register's address.
 * @return The setting, or nullptr if the register holds none. CONTROL stands
 * for ENABLE.
 */
[[nodiscard]] uint16_t *mad_setting_at(mad_card_settings *settings,
                                       uint8_t address);

/**
 * Changes settings, as a write to the card's registers does. Registers that
 * hold no setting are passed over.
 *
 * @param own The settings.
 * @param address The first register.
 * @param values What to write.
 * @param count How many registers.
 */
void mad_own_settings_write(mad_own_settings *own, uint8_t address,
                            const uint16_t *values, uint8_t count);

/**
 * Fills in settings that are not known, apart from those that have been
 * written in the meantime.
 *
 * @param own The settings.
 * @param card_id The ID of the card that they belong to.
 * @param values The settings.
 * @param is_new Whether they are only what the card came with, because it is a
 * new one.
 */
void mad_own_settings_fill_in(mad_own_settings *own, uint16_t card_id,
                              const mad_card_settings *values, bool is_new);

/**
 * Forgets the settings.
 *
 * @param own The settings.
 */
void mad_own_settings_forget(mad_own_settings *own);

#ifdef __cplusplus
}
#endif
