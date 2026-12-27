#include "contract/writes.h"

#include "contract/card_registers.h"
#include "contract/registers.h"

/** The first register that is up to the type of card. */
static constexpr unsigned CARD_SPECIFIC = 0x20;

/** The first and last register that are kept for the mailbox. */
static constexpr unsigned MAILBOX_FIRST = 0x80;
static constexpr unsigned MAILBOX_LAST = 0xBE;

/** The address after the last register. */
static constexpr unsigned REGISTERS_END = 0x100;

/** The address after the last gain and pan of a mixer. */
static constexpr unsigned GAINS_END =
    MAD_REG_INPUT_GAIN_1 + 2 * MAD_MIXER_INPUTS;
static constexpr unsigned PANS_END = MAD_REG_INPUT_PAN_1 + 2 * MAD_MIXER_INPUTS;

/**
 * Whether a register is kept for the Host, whatever is written.
 *
 * @internal
 * SHUTDOWN is part of turning the system off, which is for the Host as well.
 *
 * @param address The register.
 * @param value What is written.
 * @return Whether it is.
 */
static bool is_kept(unsigned address, uint16_t value) {
    return address == MAD_REG_RATE || address == MAD_REG_INT_FLAGS ||
           (address >= MAILBOX_FIRST && address <= MAILBOX_LAST) ||
           (address == MAD_REG_CONTROL && (value & MAD_CONTROL_SHUTDOWN) != 0);
}

/**
 * Whether a write covers part of a range of registers.
 *
 * @param command The write.
 * @param first The first register of the range.
 * @param end The address after the last one.
 * @return Whether it does.
 */
static bool covers(const mad_command *command, unsigned first, unsigned end) {
    return command->address < end &&
           command->address + 2U * command->count > first;
}

/**
 *
 */
bool mad_write_is_in_range(const mad_command *command) {
    return command->address % 2 == 0 &&
           command->address + 2U * command->count <= REGISTERS_END;
}

/**
 *
 */
bool mad_write_find(const mad_command *command, uint8_t address,
                    uint16_t *value) {
    const unsigned first = command->address;
    if (address < first || address >= first + 2U * command->count) {
        return false;
    }
    *value = command->values[(address - first) / 2];
    return true;
}

/**
 * @internal
 * The card's setup writes a mixer's gains together, and its pans, but not both.
 * CONTROL and INPUT_ENABLE have registers next to them that may not be written,
 * so they are never part of a transfer.
 */
mad_write_use mad_write_examine(const mad_command *command, uint16_t caps) {
    mad_write_use use = {.is_refused = !mad_write_is_in_range(command)};
    if (use.is_refused || command->opcode != MAD_OPCODE_WRITE) {
        return use;
    }
    for (uint8_t i = 0; i < command->count; ++i) {
        use.is_refused |=
            is_kept(command->address + 2U * i, command->values[i]);
    }
    use.needs_coordinator =
        covers(command, MAD_REG_CONTROL, MAD_REG_CONTROL + 2) ||
        covers(command, MAD_REG_INPUT_ENABLE, MAD_REG_INPUT_ENABLE + 2);

    const bool is_mixer = (caps & MAD_CAP_MIXER) != 0;
    const bool has_gains =
        is_mixer && covers(command, MAD_REG_INPUT_GAIN_1, GAINS_END);
    const bool has_pans =
        is_mixer && covers(command, MAD_REG_INPUT_PAN_1, PANS_END);
    const bool has_others =
        is_mixer ? covers(command, CARD_SPECIFIC, MAD_REG_INPUT_GAIN_1) ||
                       covers(command, PANS_END, REGISTERS_END)
                 : covers(command, CARD_SPECIFIC, REGISTERS_END);
    use.needs_transfer =
        has_others || (has_gains && has_pans) ||
        covers(command, MAD_REG_INT_ENABLE, MAD_REG_INT_ENABLE + 2);
    return use;
}
