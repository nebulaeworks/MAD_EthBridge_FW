#include "mad_sim/card.h"

#include <algorithm>
#include <utility>

namespace mad::sim {

namespace {

/** The capabilities that make a card an audio card. */
constexpr std::uint16_t audio_caps =
    MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK | MAD_CAP_MIXER;

/** Interrupts that every card enables when it starts. */
constexpr std::uint16_t default_interrupts =
    MAD_INT_READY | MAD_INT_ERROR | MAD_INT_MAILBOX;

/** The rates that the bits of RATES stand for, in units of 100 Hz. */
constexpr std::array<std::uint16_t, 8> rate_of_bit{441, 882, 1764, 3528,
                                                   480, 960, 1920, 3840};

/**
 * Whether a set of rates includes one of them.
 *
 * @param rates The set, in the format of RATES.
 * @param rate The rate, in units of 100 Hz.
 * @return Whether it is included.
 */
bool supports(std::uint16_t rates, std::uint16_t rate) {
    const auto *const found = std::ranges::find(rate_of_bit, rate);
    return found != rate_of_bit.end() &&
           ((rates >> (found - rate_of_bit.begin())) & 1) != 0;
}

} // namespace

/**
 *
 */
Card::Card(Scheduler &scheduler, const CardConfig &config)
    : scheduler_(scheduler), config_(config) {}

/**
 *
 */
Card::~Card() { ++*run_; }

/**
 *
 */
void Card::set_power(bool on) {
    if (powered_ != on) {
        powered_ = on;
        begin();
    }
}

/**
 *
 */
void Card::set_reset(bool held) {
    if (held_in_reset_ != held) {
        held_in_reset_ = held;
        begin();
    }
}

/**
 *
 */
void Card::set_clocks(bool running) {
    if (clocks_running_ != running) {
        clocks_running_ = running;
        relock();
    }
}

/**
 *
 */
std::optional<std::vector<std::uint16_t>> Card::read(std::uint8_t address,
                                                     std::size_t count) const {
    if (!answering_) {
        return std::nullopt;
    }
    std::vector<std::uint16_t> values;
    values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        values.push_back(reg(static_cast<std::uint8_t>(address + 2 * i)));
    }
    return values;
}

/**
 *
 */
bool Card::write(std::uint8_t address, std::span<const std::uint16_t> values) {
    if (!answering_) {
        return false;
    }
    for (std::uint16_t value : values) {
        write_one(address, value);
        address = static_cast<std::uint8_t>(address + 2);
    }
    update_interrupt();
    return true;
}

/**
 *
 */
bool Card::is_heard() const {
    const bool audio = (config_.caps & audio_caps) != 0;
    const std::uint16_t needed =
        audio ? MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK : MAD_STATUS_READY;
    return (reg(MAD_REG_STATUS) & needed) == needed &&
           reg(MAD_REG_CONTROL) == MAD_CONTROL_ENABLE && reg(MAD_REG_MUTE) == 0;
}

/**
 *
 */
mad_stereo Card::data_out(std::uint64_t period) const {
    return (config_.caps & MAD_CAP_AUDIO_SOURCE) != 0 && is_heard()
               ? numbered_sample(config_.id, period)
               : mad_stereo{};
}

/**
 *
 */
void Card::data_in(std::uint8_t input, std::uint64_t period,
                   mad_stereo sample) {
    recording(input).add(scheduler_.now(), period, sample, is_heard());
}

/**
 *
 */
bool Card::interrupting() const {
    return answering_ &&
           (reg(MAD_REG_INT_FLAGS) & reg(MAD_REG_INT_ENABLE)) != 0;
}

/**
 *
 */
void Card::give_command(MailboxCommand command) {
    mailbox_.add(std::move(command));
    show_command();
    update_interrupt();
}

/**
 *
 */
void Card::restart() { begin(); }

/**
 *
 */
void Card::hang() {
    ++*run_;
    answering_ = false;
    update_interrupt();
}

/**
 *
 */
void Card::break_down() {
    broken_ = true;
    hang();
}

/**
 *
 */
void Card::begin() {
    ++*run_;
    answering_ = false;
    registers_.fill(0);
    mailbox_.clear();
    update_interrupt();
    if (!powered_ || held_in_reset_ || broken_) {
        return;
    }

    reg(MAD_REG_ID) = config_.id;
    reg(MAD_REG_CONTRACT) = config_.contract;
    reg(MAD_REG_CAPS) = config_.caps;
    reg(MAD_REG_RATES) = config_.rates;
    reg(MAD_REG_INPUT_COUNT) = config_.input_count;
    reg(MAD_REG_CONTROL) = MAD_CONTROL_MUTE;
    reg(MAD_REG_GAIN_L) = config_.gain;
    reg(MAD_REG_GAIN_R) = config_.gain;
    reg(MAD_REG_INT_ENABLE) = default_interrupts;
    if ((config_.caps & MAD_CAP_MIXER) != 0) {
        for (std::uint8_t input = 0; input < 15; ++input) {
            reg(static_cast<std::uint8_t>(MAD_REG_INPUT_GAIN_1 + 2 * input)) =
                0x7FFF;
        }
    }

    later(config_.boot_time, [this] {
        answering_ = true;
        show_command();
    });
    later(config_.ready_time,
          [this] { set_status(MAD_STATUS_READY, true, MAD_INT_READY); });
}

/**
 *
 */
void Card::later(Duration delay, std::function<void()> action) {
    scheduler_.after(delay, [this, run = run_, started_in = *run_,
                             action = std::move(action)] {
        if (*run == started_in) {
            action();
            update_interrupt();
        }
    });
}

/**
 *
 */
void Card::show_command() {
    if (answering_ && mailbox_.show_next(registers_)) {
        reg(MAD_REG_INT_FLAGS) |= MAD_INT_MAILBOX;
    }
}

/**
 *
 */
void Card::update_interrupt() {
    if (was_interrupting_ != interrupting()) {
        was_interrupting_ = interrupting();
        if (on_interrupt_) {
            on_interrupt_();
        }
    }
}

/**
 *
 */
void Card::set_status(std::uint16_t bits, bool on, std::uint16_t interrupt) {
    std::uint16_t &status = reg(MAD_REG_STATUS);
    const auto changed =
        static_cast<std::uint16_t>(on ? status | bits : status & ~bits);
    if (changed != status) {
        status = changed;
        reg(MAD_REG_INT_FLAGS) |= interrupt;
    }
}

/**
 *
 */
void Card::relock() {
    const std::uint64_t attempt = ++lock_attempt_;
    const std::uint16_t rate = reg(MAD_REG_RATE);
    const bool audio = (config_.caps & audio_caps) != 0;
    const bool supported = supports(config_.rates, rate);
    set_status(MAD_STATUS_CLOCK_LOCK, false, MAD_INT_CLOCK_LOCK);
    set_status(MAD_STATUS_BAD_RATE, audio && rate != 0 && !supported,
               MAD_INT_BAD_RATE);
    if (!audio || !supported || !clocks_running_) {
        return;
    }
    later(config_.lock_time, [this, attempt] {
        if (attempt == lock_attempt_) {
            set_status(MAD_STATUS_CLOCK_LOCK, true, MAD_INT_CLOCK_LOCK);
        }
    });
}

/**
 *
 */
void Card::write_one(std::uint8_t address, std::uint16_t value) {
    constexpr std::uint8_t last_gain = MAD_REG_INPUT_GAIN_1 + 2 * 14;
    constexpr std::uint8_t last_pan = MAD_REG_INPUT_PAN_1 + 2 * 14;
    constexpr std::uint8_t last_data = MAD_REG_MBOX_DATA_1 + 2 * 15;
    const bool mixer = (config_.caps & MAD_CAP_MIXER) != 0;

    switch (address) {
    case MAD_REG_CONTROL:
        if ((value & MAD_CONTROL_RESET) != 0) {
            // After this transfer, so that the rest of it is still answered.
            later(Duration::zero(), [this] { restart(); });
        }
        if ((value & MAD_CONTROL_SHUTDOWN) != 0) {
            later(config_.shutdown_time,
                  [this] { set_status(MAD_STATUS_SHUTDOWN_OK, true, 0); });
        }
        reg(address) = value & (MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE |
                                MAD_CONTROL_SHUTDOWN);
        break;
    case MAD_REG_RATE:
        reg(address) = value;
        relock();
        break;
    case MAD_REG_INT_FLAGS:
        reg(address) = static_cast<std::uint16_t>(reg(address) & ~value);
        break;
    case MAD_REG_MBOX_STATUS:
        reg(address) = value;
        later(config_.mailbox_time, [this] {
            mailbox_.take_result(registers_, scheduler_.now());
            show_command();
        });
        break;
    case MAD_REG_EVENT_TYPE + 4: // EVENT_FLAGS, which is written last
        reg(address) = value;
        mailbox_.take_event(registers_, scheduler_.now());
        break;
    case MAD_REG_GAIN_L:
    case MAD_REG_GAIN_R:
    case MAD_REG_MUTE:
    case MAD_REG_INPUT_ENABLE:
    case MAD_REG_INT_ENABLE:
    case MAD_REG_MBOX_RESULT:
    case MAD_REG_EVENT_TYPE:
    case MAD_REG_EVENT_TYPE + 2:
        reg(address) = value;
        break;
    default:
        if (address >= MAD_REG_MBOX_DATA_1 && address <= last_data) {
            reg(address) = value;
        }
        if (mixer &&
            ((address >= MAD_REG_INPUT_GAIN_1 && address <= last_gain) ||
             (address >= MAD_REG_INPUT_PAN_1 && address <= last_pan))) {
            reg(address) = value;
        }
        break;
    }
}

} // namespace mad::sim
