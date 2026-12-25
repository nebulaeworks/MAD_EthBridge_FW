/**
 * @file
 * Card: a simulated card, seen from its 40-pin connector.
 */

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mad_bridge/audio_frame.h"
#include "mad_bridge/registers.h"

#include "mad_sim/mailbox.h"
#include "mad_sim/recording.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/time.h"

namespace mad::sim {

/**
 * What a card is, and how long it takes over things.
 */
struct CardConfig {
    /** Its ID register. */
    std::uint16_t id{0x0001};

    /** The contract version it follows. */
    std::uint16_t contract{MAD_VERSION_CODE(2, 0, 0)};

    /** Its capability flags. */
    std::uint16_t caps{MAD_CAP_AUDIO_SINK};

    /** The rates it supports. */
    std::uint16_t rates{MAD_RATE_48000};

    /** Its INPUT_COUNT register. */
    std::uint16_t input_count{0x0101};

    /** The gain it starts with, left and right. */
    std::uint16_t gain{0x7FFF};

    /** From reset to answering on I2C. */
    Duration boot_time{std::chrono::milliseconds(100)};

    /** From reset to setting READY. */
    Duration ready_time{std::chrono::milliseconds(300)};

    /** From having both clocks and a rate to setting CLOCK_LOCK. */
    Duration lock_time{std::chrono::milliseconds(50)};

    /** From being told to shut down to setting SHUTDOWN_OK. */
    Duration shutdown_time{std::chrono::milliseconds(100)};

    /** From a completed mailbox command to taking its result. */
    Duration mailbox_time{std::chrono::microseconds(100)};
};

/**
 * A card as the Host sees it: its power and reset pins, its clocks, its audio
 * data and its registers.
 */
class Card {
  public:
    /** Registers in the 8-bit address space, at even addresses only. */
    static constexpr std::size_t register_count = 128;

    /**
     * Creates a card with no power, held in reset.
     *
     * @param scheduler The simulated time. Must outlive the card.
     * @param config What the card is.
     */
    Card(Scheduler &scheduler, const CardConfig &config);

    /** Events refer to the card, so it cannot be copied or moved. */
    Card(const Card &) = delete;

    /**
     * Events refer to the card, so it cannot be copied or moved.
     *
     * @return Nothing.
     */
    Card &operator=(const Card &) = delete;

    /** Leaves any events still to come with nothing to do. */
    ~Card();

    /**
     * Switches V_BUS.
     *
     * @param on Whether it is on.
     */
    void set_power(bool on);

    /**
     * Drives RESET_N.
     *
     * @param held Whether it is low.
     */
    void set_reset(bool held);

    /**
     * Starts or stops MCLK, BCLK and LRCLK.
     *
     * @param running Whether they run.
     */
    void set_clocks(bool running);

    /**
     * Reads registers over I2C.
     *
     * @param address The first register.
     * @param count How many registers.
     * @return Their values, or std::nullopt if the card does not answer.
     */
    [[nodiscard]] std::optional<std::vector<std::uint16_t>>
    read(std::uint8_t address, std::size_t count) const;

    /**
     * Writes registers over I2C. They all take effect together.
     *
     * @param address The first register.
     * @param values What to write.
     * @return Whether the card answered.
     */
    bool write(std::uint8_t address, std::span<const std::uint16_t> values);

    /**
     * Looks at a register from the outside, whether or not the card answers.
     *
     * @param address Its address.
     * @return Its value.
     */
    [[nodiscard]] std::uint16_t look_at(std::uint8_t address) const {
        return reg(address);
    }

    /**
     * Whether the card can be heard: it is READY, enabled and not muted in any
     * way, and is locked to its clocks if it needs them.
     *
     * @return Whether it can.
     */
    [[nodiscard]] bool is_heard() const;

    /**
     * The sample on DATA_OUT.
     *
     * @param period The number of the LRCLK period.
     * @return The numbered sample for that period, or silence if the card is
     * not a source or can't be heard.
     */
    [[nodiscard]] mad_stereo data_out(std::uint64_t period) const;

    /**
     * Puts a sample on a DATA_IN pin.
     *
     * @param input Which input, 1-15.
     * @param period The number of the LRCLK period.
     * @param sample The sample.
     */
    void data_in(std::uint8_t input, std::uint64_t period, mad_stereo sample);

    /**
     * What an input has received.
     *
     * @param input Which input, 1-15.
     * @return The recording. It goes on even if the card restarts.
     */
    [[nodiscard]] Recording &recording(std::uint8_t input) {
        return recordings_.at(input - std::size_t{1});
    }

    /**
     * Whether the card holds INT_N low.
     *
     * @return Whether INT_N is low.
     */
    [[nodiscard]] bool interrupting() const;

    /**
     * Sets what to run each time INT_N changes.
     *
     * @param action What to run.
     */
    void on_interrupt(std::function<void()> action) {
        on_interrupt_ = std::move(action);
    }

    /**
     * Puts a command into the card's mailbox, behind any others.
     *
     * @param command The command.
     */
    void give_command(MailboxCommand command);

    /**
     * The card's mailbox.
     *
     * @return The mailbox.
     */
    [[nodiscard]] const Mailbox &mailbox() const { return mailbox_; }

    /** Restarts the card by itself, as a crash would. */
    void restart();

    /** Makes the card stop answering, until it is reset or loses power. */
    void hang();

    /** Makes the card stop answering for good, whatever is done to it. */
    void break_down();

  private:
    /**
     * Starts again from reset if the card has power and is not held in
     * reset. Otherwise it stops.
     */
    void begin();

    /**
     * Runs something later, unless the card restarts first.
     *
     * @param delay How long to wait.
     * @param action What to run.
     */
    void later(Duration delay, std::function<void()> action);

    /**
     * One register.
     *
     * @param address Its address.
     * @return Its value.
     */
    std::uint16_t &reg(std::uint8_t address) { return registers_[address / 2]; }

    /**
     * One register.
     *
     * @param address Its address.
     * @return Its value.
     */
    [[nodiscard]] std::uint16_t reg(std::uint8_t address) const {
        return registers_[address / 2];
    }

    /**
     * Changes bits of STATUS, and latches an interrupt if they changed.
     *
     * @param bits The bits.
     * @param on Whether to set them.
     * @param interrupt The interrupt that goes with them, or 0.
     */
    void set_status(std::uint16_t bits, bool on, std::uint16_t interrupt);

    /** Starts locking to the clocks again, if the card can. */
    void relock();

    /** Shows the next command in the mailbox, if there is room for it. */
    void show_command();

    /** Says so if INT_N has changed. */
    void update_interrupt();

    /**
     * Writes one register, as far as the contract allows it.
     *
     * @param address Its address.
     * @param value What to write.
     */
    void write_one(std::uint8_t address, std::uint16_t value);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** What the card is. */
    CardConfig config_;

    /** Whether V_BUS is on. */
    bool powered_{};

    /** Whether RESET_N is low. */
    bool held_in_reset_{true};

    /** Whether the clocks run. */
    bool clocks_running_{};

    /** Whether the card has stopped working for good. */
    bool broken_{};

    /** Whether the card answers on I2C. */
    bool answering_{};

    /** The registers, by address divided by 2. */
    std::array<std::uint16_t, register_count> registers_{};

    /** What its inputs have received. */
    std::array<Recording, 15> recordings_;

    /** Its mailbox. */
    Mailbox mailbox_;

    /** What to run each time INT_N changes. */
    std::function<void()> on_interrupt_;

    /** Whether INT_N was low when that last ran. */
    bool was_interrupting_{};

    /** Rises with each restart. Shared with the events still to come, so
     * they can tell whether they are out of date, even once the card has
     * gone. */
    std::shared_ptr<std::uint64_t> run_{std::make_shared<std::uint64_t>(0)};

    /** Rises each time locking starts again. */
    std::uint64_t lock_attempt_{};
};

} // namespace mad::sim
