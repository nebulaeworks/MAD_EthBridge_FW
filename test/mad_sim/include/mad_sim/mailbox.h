/**
 * @file
 * Mailbox: how a simulated controller card gives commands to the Host, and
 * hears about events.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

#include "mad_sim/time.h"

namespace mad::sim {

/**
 * A command that a controller gives to the Host.
 */
struct MailboxCommand {
    /** The handle of the card it is for, or 0x0008 for the Host. */
    std::uint16_t target{};

    /** The first register. */
    std::uint16_t address{};

    /** Whether it is a read. */
    bool is_read{};

    /** How many registers. */
    std::uint16_t count{1};

    /** What to write. */
    std::vector<std::uint16_t> values;
};

/**
 * How a command ended.
 */
struct MailboxReply {
    /** When. */
    Time at{};

    /** What MBOX_RESULT held. */
    std::uint16_t result{};

    /** What was read, if it was a read. */
    std::vector<std::uint16_t> values;
};

/**
 * An event that the Host told the card about.
 */
struct MailboxEvent {
    /** When. */
    Time at{};

    /** What EVENT_TYPE held. */
    std::uint16_t type{};

    /** What EVENT_CARD held. */
    std::uint16_t card{};

    /** What EVENT_FLAGS held. */
    std::uint16_t flags{};
};

/**
 * The card's side of the mailbox. It shows one command at a time in the
 * registers, which belong to the card.
 */
class Mailbox {
  public:
    /** The card's registers, by address divided by 2. */
    using Registers = std::span<std::uint16_t>;

    /**
     * Adds a command behind those that wait.
     *
     * @param command The command.
     */
    void add(MailboxCommand command);

    /**
     * Shows the next command, if there is one and none is shown.
     *
     * @param registers The card's registers.
     * @return Whether a command has appeared, for which the card has to raise
     * an interrupt.
     */
    bool show_next(Registers registers);

    /**
     * Takes the result of the command that is shown, if the Host has completed
     * it, and shows none.
     *
     * @param registers The card's registers.
     * @param now The current time.
     */
    void take_result(Registers registers, Time now);

    /**
     * Notes the event that the Host has just written.
     *
     * @param registers The card's registers.
     * @param now The current time.
     */
    void take_event(Registers registers, Time now);

    /** Forgets every command, as a restart does. What has already happened
     * stays on record. */
    void clear() { commands_.clear(); }

    /**
     * How many commands have not been completed.
     *
     * @return The number of commands.
     */
    [[nodiscard]] std::size_t waiting() const { return commands_.size(); }

    /**
     * Every command that has been completed, in order.
     *
     * @return How they ended.
     */
    [[nodiscard]] const std::vector<MailboxReply> &replies() const {
        return replies_;
    }

    /**
     * Every event so far, in order.
     *
     * @return The events.
     */
    [[nodiscard]] const std::vector<MailboxEvent> &events() const {
        return events_;
    }

  private:
    /** The command that is shown, if any, and those that wait. */
    std::deque<MailboxCommand> commands_;

    /** How the commands so far ended. */
    std::vector<MailboxReply> replies_;

    /** The events so far. */
    std::vector<MailboxEvent> events_;
};

} // namespace mad::sim
