#include "mad_sim/mailbox.h"

#include <algorithm>
#include <utility>

#include "mad_bridge/registers.h"

namespace mad::sim {

namespace {

/** Where the mailbox registers are among the card's. */
constexpr std::size_t status = MAD_REG_MBOX_STATUS / 2;
constexpr std::size_t target = MAD_REG_MBOX_TARGET / 2;
constexpr std::size_t first_address = MAD_REG_MBOX_REG / 2;
constexpr std::size_t length = MAD_REG_MBOX_LENGTH / 2;
constexpr std::size_t opcode = MAD_REG_MBOX_OPCODE / 2;
constexpr std::size_t result = MAD_REG_MBOX_RESULT / 2;
constexpr std::size_t event_type = MAD_REG_EVENT_TYPE / 2;
constexpr std::size_t data = MAD_REG_MBOX_DATA_1 / 2;

/** How many values a command can have. */
constexpr std::size_t data_size = 16;

} // namespace

/**
 *
 */
void Mailbox::add(MailboxCommand command) {
    commands_.push_back(std::move(command));
}

/**
 *
 */
bool Mailbox::show_next(Registers registers) {
    if (commands_.empty() || registers[status] != MAD_MAILBOX_EMPTY) {
        return false;
    }
    const MailboxCommand &command = commands_.front();
    registers[target] = command.target;
    registers[first_address] = command.address;
    registers[length] = command.count;
    registers[opcode] = command.is_read ? 1 : 0;
    registers[result] = 0;
    const Registers shown = registers.subspan(data, data_size);
    std::ranges::fill(shown, std::uint16_t{0});
    const std::size_t count = std::min(command.values.size(), data_size);
    std::ranges::copy_n(command.values.begin(),
                        static_cast<std::ptrdiff_t>(count), shown.begin());
    registers[status] = MAD_MAILBOX_PENDING;
    return true;
}

/**
 *
 */
void Mailbox::take_result(Registers registers, Time now) {
    if (commands_.empty() || registers[status] != MAD_MAILBOX_COMPLETE) {
        return;
    }
    const MailboxCommand &command = commands_.front();
    MailboxReply reply{.at = now, .result = registers[result], .values = {}};
    if (command.is_read) {
        const Registers shown = registers.subspan(
            data, std::min<std::size_t>(command.count, data_size));
        reply.values.assign(shown.begin(), shown.end());
    }
    replies_.push_back(std::move(reply));
    commands_.pop_front();
    registers[status] = MAD_MAILBOX_EMPTY;
}

/**
 *
 */
void Mailbox::take_event(Registers registers, Time now) {
    events_.push_back({.at = now,
                       .type = registers[event_type],
                       .card = registers[event_type + 1],
                       .flags = registers[event_type + 2]});
}

} // namespace mad::sim
