/**
 * @file
 * @test
 * How a bridge sets up its own card: the order in which it gives it a rate,
 * clocks and settings, and when it lets the card be heard.
 */

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_card Card
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** One millisecond, in nanoseconds. */
constexpr std::uint64_t ms = 1'000'000;

/** One second, in nanoseconds. */
constexpr std::uint64_t second = 1000 * ms;

/** The volume that the card starts with. */
constexpr std::uint16_t own_gain = 0x7000;

/**
 * Something that was done to the card.
 */
struct Step {
    /** What it was. */
    mad_action action;

    /** When, in nanoseconds. */
    std::uint64_t at;
};

/**
 * A card made of nothing but registers, and the part of the bridge that looks
 * after it.
 */
struct Bench {
    /** The part of the bridge under test. */
    mad_card card{};

    /** The time, in nanoseconds. */
    std::uint64_t now{};

    /** The card's registers, by address divided by 2. */
    std::array<std::uint16_t, 128> registers{};

    /** Its CAPS. */
    std::uint16_t caps{MAD_CAP_AUDIO_SINK};

    /** Its card ID. */
    std::uint16_t id{0x0042};

    /** Whether it answers. */
    bool answers{true};

    /** Whether it can lock to its clocks. */
    bool locks{true};

    /** Whether its clocks run. */
    bool clocks{};

    /** Everything that was done to it, apart from reading it. */
    std::vector<Step> steps;

    /** What the system asks of it. */
    mad_card_orders orders{.rate = 480,
                           .bridge_rates = MAD_RATE_48000 | MAD_RATE_96000,
                           .may_start_clocks = true,
                           .audible = true};

    /**
     * Prepares a card, without plugging it in.
     *
     * @param capabilities Its CAPS.
     */
    explicit Bench(std::uint16_t capabilities = MAD_CAP_AUDIO_SINK)
        : caps(capabilities) {
        mad_card_start(&card, 0);
        mad_card_set_orders(&card, &orders);
        reset();
    }

    /**
     * One of the card's registers.
     *
     * @param address Its address.
     * @return The register.
     */
    std::uint16_t &reg(std::uint8_t address) {
        return registers.at(address / 2);
    }

    /** Gives every register its reset value, for a card that is READY. */
    void reset() {
        registers.fill(0);
        reg(MAD_REG_ID) = id;
        reg(MAD_REG_CONTRACT) = MAD_VERSION_CODE(2, 0, 0);
        reg(MAD_REG_CAPS) = caps;
        reg(MAD_REG_RATES) = MAD_RATE_48000 | MAD_RATE_96000;
        reg(MAD_REG_STATUS) = MAD_STATUS_READY;
        reg(MAD_REG_CONTROL) = MAD_CONTROL_MUTE;
        reg(MAD_REG_GAIN_L) = own_gain;
        reg(MAD_REG_GAIN_R) = own_gain;
        if ((caps & MAD_CAP_MIXER) != 0) {
            for (std::uint8_t i = 0; i < 15; ++i) {
                reg(static_cast<std::uint8_t>(0x22 + 2 * i)) = 0x7FFF;
            }
        }
    }

    /** Restarts the card by itself, as a crash would. */
    void crash() {
        reset();
        reg(MAD_REG_INT_FLAGS) = MAD_INT_READY;
    }

    /**
     * Plugs the card in, and waits until it has been identified.
     */
    void plug_in() {
        mad_card_set_present(&card, {now}, true);
        run_for(50 * ms);
    }

    /** Sets or clears CLOCK_LOCK, as the clocks and RATE call for. */
    void lock() {
        std::uint16_t &status = reg(MAD_REG_STATUS);
        const bool locked = locks && clocks && reg(MAD_REG_RATE) != 0;
        status = static_cast<std::uint16_t>(
            locked ? status | MAD_STATUS_CLOCK_LOCK
                   : status & ~MAD_STATUS_CLOCK_LOCK);
    }

    /**
     * Does what the bridge asks for.
     *
     * @param action What it asks for.
     */
    void carry_out(const mad_action &action) {
        if (action.kind != MAD_ACTION_CARD_READ) {
            steps.push_back({action, now});
        }
        const std::span held = std::span(registers).subspan(
            action.kind == MAD_ACTION_CARD_READ ||
                    action.kind == MAD_ACTION_CARD_WRITE
                ? action.address / 2
                : 0);
        switch (action.kind) {
        case MAD_ACTION_CARD_RESET:
        case MAD_ACTION_CARD_POWER:
            reset();
            break;
        case MAD_ACTION_CARD_CLOCKS:
            clocks = action.on;
            break;
        case MAD_ACTION_CARD_READ:
            mad_card_done(&card, {now}, answers, held.data());
            return;
        case MAD_ACTION_CARD_WRITE:
            if (answers && action.address == MAD_REG_INT_FLAGS) {
                held[0] = 0;
            } else if (answers) {
                std::ranges::copy(std::span(action.values, action.count),
                                  held.begin());
            }
            lock();
            mad_card_done(&card, {now}, answers, nullptr);
            return;
        case MAD_ACTION_SEND_FRAME:
            FAIL("a card sends no frames");
        }
        lock();
    }

    /**
     * Lets time pass, waking the bridge only when it asks to be.
     *
     * @param duration How long, in nanoseconds.
     */
    void run_for(std::uint64_t duration) {
        const std::uint64_t end = now + duration;
        int left = 10000;
        do {
            mad_action action;
            while (mad_card_poll(&card, {now}, &action)) {
                REQUIRE(--left > 0);
                carry_out(action);
            }
            now = std::max(now, std::min(mad_card_next_poll(&card).ns, end));
        } while (now < end);
    }

    /**
     * Writes one of the card's settings, as the coordinator would.
     *
     * @param address The register.
     * @param value What to write.
     */
    void set(std::uint8_t address, std::uint16_t value) {
        mad_card_write(&card, address, &value, 1);
    }

    /**
     * Changes the sample rate, as the coordinator would.
     *
     * @param rate The rate, in units of 100 Hz.
     */
    void set_rate(std::uint16_t rate) {
        orders.rate = rate;
        mad_card_set_orders(&card, &orders);
    }

    /**
     * Whether the card can be heard.
     *
     * @return Whether it is enabled and not muted.
     */
    bool is_heard() {
        return reg(MAD_REG_CONTROL) == MAD_CONTROL_ENABLE &&
               reg(MAD_REG_MUTE) == 0;
    }

    /**
     * Finds the first step of one kind.
     *
     * @param kind The kind of action.
     * @param address The first register, for a write.
     * @return Its place among the steps, or their number if there is none.
     */
    [[nodiscard]] std::size_t
    find(mad_action_kind kind, std::uint8_t address = MAD_REG_CONTROL) const {
        const auto found = std::ranges::find_if(steps, [&](const Step &step) {
            return step.action.kind == kind && (kind != MAD_ACTION_CARD_WRITE ||
                                                step.action.address == address);
        });
        return static_cast<std::size_t>(found - steps.begin());
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A new card that has just been identified}
 * @WHEN{It is enabled}
 * @THEN{It has its rate and its clocks first, and is only unmuted once it has
 * locked to them}
 * @END_SCENARIO
 */
TEST_CASE("A card is unmuted once it has locked to its clocks") {
    GIVEN("a new card that has just been identified") {
        Bench bench;
        bench.plug_in();
        REQUIRE(mad_card_needs_settings(&bench.card));
        REQUIRE_FALSE(mad_card_knows_settings(&bench.card));
        mad_card_restore(&bench.card, nullptr);
        REQUIRE_FALSE(mad_card_needs_settings(&bench.card));
        REQUIRE(mad_card_knows_settings(&bench.card));

        THEN("its settings are the values it came with") {
            REQUIRE(bench.card.own.untouched);
            REQUIRE(bench.card.own.values.gain_left == own_gain);
            REQUIRE(bench.card.own.values.enable == 0);
            bench.run_for(1 * second);
            REQUIRE(bench.reg(MAD_REG_CONTROL) == MAD_CONTROL_MUTE);
        }

        WHEN("it is enabled") {
            bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
            bench.run_for(1 * second);

            THEN("it has its rate and clocks first, and is unmuted last") {
                REQUIRE(bench.is_heard());
                const auto rate =
                    bench.find(MAD_ACTION_CARD_WRITE, MAD_REG_RATE);
                const auto clocks = bench.find(MAD_ACTION_CARD_CLOCKS);
                const auto enable = bench.find(MAD_ACTION_CARD_WRITE);
                REQUIRE(rate < clocks);
                REQUIRE(clocks < enable);
                REQUIRE(bench.steps[clocks].action.on);
                REQUIRE(bench.steps[clocks].action.rate == 480);
                REQUIRE(bench.steps[enable].action.count == 4);
                REQUIRE(bench.steps[enable].action.values[0] ==
                        (MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE));
                REQUIRE(bench.steps.back().action.values[0] ==
                        MAD_CONTROL_ENABLE);
                REQUIRE(bench.card.faults == 0);
            }
        }

        WHEN("it is enabled but never locks") {
            bench.locks = false;
            bench.lock();
            bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
            bench.run_for(490 * ms);
            REQUIRE(bench.card.faults == 0);
            bench.run_for(30 * ms);

            THEN("fault 3 is reported after 500 ms, and it stays muted") {
                REQUIRE(bench.card.faults == 1 << MAD_FAULT_NO_CLOCK_LOCK);
                REQUIRE_FALSE(bench.is_heard());
            }

            THEN("it carries on if it locks after all") {
                bench.locks = true;
                bench.lock();
                bench.run_for(200 * ms);
                REQUIRE(bench.card.faults == 0);
                REQUIRE(bench.is_heard());
            }

            THEN("disabling it ends the fault") {
                bench.set(MAD_REG_CONTROL, 0);
                bench.run_for(200 * ms);
                REQUIRE(bench.card.faults == 0);
            }
        }

        WHEN("it loses its lock while it plays") {
            bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
            bench.run_for(1 * second);
            REQUIRE(bench.is_heard());
            bench.locks = false;
            bench.lock();
            bench.run_for(2 * second);

            THEN("that is noticed within 2 s") {
                REQUIRE(bench.card.faults == 1 << MAD_FAULT_NO_CLOCK_LOCK);
                REQUIRE_FALSE(bench.is_heard());
            }
        }

        WHEN("the rest of the system does not want it to be heard") {
            bench.orders.audible = false;
            mad_card_set_orders(&bench.card, &bench.orders);
            bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
            bench.run_for(1 * second);

            THEN("it is enabled and stays muted") {
                REQUIRE(bench.reg(MAD_REG_CONTROL) ==
                        (MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE));
                REQUIRE(bench.card.faults == 0);
            }
        }
    }

    GIVEN("a card that handles no audio, on a bridge without clocks") {
        Bench bench(MAD_CAP_HID);
        bench.reg(MAD_REG_RATES) = 0;
        bench.orders.may_start_clocks = false;
        mad_card_set_orders(&bench.card, &bench.orders);
        bench.plug_in();
        mad_card_restore(&bench.card, nullptr);

        WHEN("it is enabled") {
            bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
            bench.run_for(1 * second);

            THEN("it is unmuted without a rate or a lock") {
                REQUIRE(bench.is_heard());
                REQUIRE(bench.reg(MAD_REG_RATE) == 0);
                REQUIRE(bench.card.faults == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A mixer that plays, with settings that a user has changed}
 * @WHEN{It restarts by itself, or is swapped}
 * @THEN{It has all of its settings back before it is heard again, and another
 * card gets none of them}
 * @END_SCENARIO
 */
TEST_CASE("A card has its settings back before it is heard") {
    GIVEN("a mixer that plays, with settings that a user has changed") {
        Bench bench(MAD_CAP_MIXER);
        bench.plug_in();
        mad_card_settings settings{};
        settings.enable = 1;
        settings.input_enable = 0x0003;
        settings.gain_left = 0x0100;
        settings.gain_right = 0x0200;
        settings.input_gain[4] = 0x1234;
        settings.input_pan[14] = 0x4321;
        mad_card_restore(&bench.card, &settings);
        bench.run_for(1 * second);
        REQUIRE(bench.is_heard());
        REQUIRE_FALSE(bench.card.own.untouched);
        const auto check = [&] {
            REQUIRE(bench.is_heard());
            REQUIRE(bench.reg(MAD_REG_INPUT_ENABLE) == 0x0003);
            REQUIRE(bench.reg(MAD_REG_GAIN_L) == 0x0100);
            REQUIRE(bench.reg(MAD_REG_GAIN_R) == 0x0200);
            REQUIRE(bench.reg(MAD_REG_INPUT_GAIN_1 + 2 * 4) == 0x1234);
            REQUIRE(bench.reg(MAD_REG_INPUT_PAN_1 + 2 * 14) == 0x4321);
        };
        check();
        bench.steps.clear();

        WHEN("it restarts by itself") {
            bench.crash();
            bench.run_for(2 * second);

            THEN("everything is written before it is unmuted (contract test "
                 "13)") {
                check();
                const auto last = bench.steps.back();
                REQUIRE(last.action.address == MAD_REG_CONTROL);
                for (const std::uint8_t address :
                     {MAD_REG_INPUT_GAIN_1, MAD_REG_INPUT_PAN_1,
                      MAD_REG_INPUT_ENABLE}) {
                    CAPTURE(address);
                    REQUIRE(bench.find(MAD_ACTION_CARD_WRITE, address) <
                            bench.find(MAD_ACTION_CARD_WRITE));
                }
            }
        }

        WHEN("it is taken out and put back") {
            mad_card_set_present(&bench.card, {bench.now}, false);
            bench.run_for(1 * second);
            REQUIRE_FALSE(mad_card_knows_settings(&bench.card));
            bench.plug_in();
            bench.run_for(1 * second);

            THEN("it has its settings back") { check(); }
        }

        WHEN("another card takes its place") {
            mad_card_set_present(&bench.card, {bench.now}, false);
            bench.run_for(1 * second);
            bench.id = 0x0043;
            bench.plug_in();
            bench.run_for(1 * second);

            THEN("that one is new, and gets none of them (contract test 15)") {
                REQUIRE(mad_card_knows_settings(&bench.card));
                REQUIRE(bench.card.own.untouched);
                REQUIRE(bench.card.own.card_id == 0x0043);
                REQUIRE(bench.card.own.values.input_gain[4] == 0x7FFF);
                REQUIRE(bench.reg(MAD_REG_GAIN_L) == own_gain);
                REQUIRE_FALSE(bench.is_heard());
            }
        }

        WHEN("it does not answer now and then") {
            bench.set(MAD_REG_INPUT_GAIN_1, 0x0055);
            bench.set(MAD_REG_GAIN_L, 0x0066);
            bench.answers = false;
            bench.run_for(15 * ms);
            bench.answers = true;
            bench.run_for(100 * ms);

            THEN("what it missed is written again") {
                REQUIRE(bench.reg(MAD_REG_INPUT_GAIN_1) == 0x0055);
                REQUIRE(bench.reg(MAD_REG_GAIN_L) == 0x0066);
                REQUIRE(bench.card.faults == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A card that plays}
 * @WHEN{The sample rate changes}
 * @THEN{It has 20 ms to mute before its clocks stop, and is unmuted once it
 * has locked again}
 * @END_SCENARIO
 */
TEST_CASE("A card is muted while its sample rate changes") {
    GIVEN("a card that plays") {
        Bench bench;
        bench.plug_in();
        mad_card_restore(&bench.card, nullptr);
        bench.set(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
        bench.run_for(1 * second);
        REQUIRE(bench.is_heard());
        bench.steps.clear();

        WHEN("the sample rate changes to one that it supports") {
            bench.set_rate(960);
            bench.run_for(200 * ms);

            THEN("it is muted for 20 ms before anything else happens") {
                REQUIRE(bench.steps.size() == 5);
                REQUIRE(bench.steps[0].action.values[0] ==
                        (MAD_CONTROL_ENABLE | MAD_CONTROL_MUTE));
                REQUIRE(bench.steps[1].action.kind == MAD_ACTION_CARD_CLOCKS);
                REQUIRE_FALSE(bench.steps[1].action.on);
                REQUIRE(bench.steps[1].at - bench.steps[0].at == 20 * ms);
                REQUIRE(bench.steps[2].action.address == MAD_REG_RATE);
                REQUIRE(bench.steps[2].action.values[0] == 960);
                REQUIRE(bench.steps[3].action.on);
                REQUIRE(bench.steps[3].action.rate == 960);
                REQUIRE(bench.is_heard());
            }
        }

        WHEN("the sample rate changes to one that it does not support") {
            bench.set_rate(1920);
            bench.run_for(1 * second);

            THEN("it has no rate and no clocks, and that is not a fault") {
                REQUIRE(bench.reg(MAD_REG_RATE) == 0);
                REQUIRE_FALSE(bench.clocks);
                REQUIRE(bench.reg(MAD_REG_CONTROL) == MAD_CONTROL_MUTE);
                REQUIRE(bench.card.faults == 0);
                REQUIRE(bench.card.own.values.enable == 1);
            }

            THEN("it plays again once there is one that it does") {
                bench.set_rate(480);
                bench.run_for(200 * ms);
                REQUIRE(bench.is_heard());
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
