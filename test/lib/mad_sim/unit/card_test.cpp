/**
 * @file
 * @test
 * Card: whether the simulated card follows the card contract.
 */

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

using namespace std::chrono_literals;

namespace mad::sim::test::unit {

/**
 * @defgroup mad_sim_test_unit_card Card
 * @ingroup mad_sim_test_unit
 * @{
 */

namespace {

/**
 * Reads one register of a card that has to answer.
 *
 * @param card The card.
 * @param address The register.
 * @return Its value.
 */
unsigned read_one(const Card &card, std::uint8_t address) {
    const auto values = card.read(address, 1);
    REQUIRE(values.has_value());
    return values.value().front();
}

/**
 * Writes one register of a card that has to answer.
 *
 * @param card The card.
 * @param address The register.
 * @param value What to write.
 */
void write_one(Card &card, std::uint8_t address, std::uint16_t value) {
    REQUIRE(card.write(address, std::array{value}));
}

/**
 * Powers a card and releases its reset.
 *
 * @param card The card.
 */
void switch_on(Card &card) {
    card.set_power(true);
    card.set_reset(false);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A card with no power}
 * @WHEN{It is powered and released from reset}
 * @THEN{It answers, then becomes READY, with its registers at their reset
 * values}
 * @END_SCENARIO
 */
TEST_CASE("Card starts as the contract describes") {
    GIVEN("a card with no power") {
        Scheduler scheduler;
        Card card(scheduler, {});
        REQUIRE_FALSE(card.read(MAD_REG_ID, 1));

        WHEN("it is powered but held in reset") {
            card.set_power(true);
            scheduler.run_for(1s);

            THEN("it does not answer") {
                REQUIRE_FALSE(card.read(MAD_REG_ID, 1));
            }
        }

        WHEN("it is powered and released from reset") {
            switch_on(card);
            scheduler.run_for(150ms);

            THEN("it answers, then becomes READY") {
                REQUIRE(read_one(card, MAD_REG_STATUS) == 0);
                REQUIRE(read_one(card, MAD_REG_CONTROL) == 0x0002);
                REQUIRE(read_one(card, MAD_REG_INT_ENABLE) == 0x0051);
                REQUIRE(read_one(card, MAD_REG_RATE) == 0);
                REQUIRE_FALSE(card.interrupting());
                scheduler.run_for(200ms);
                REQUIRE(read_one(card, MAD_REG_STATUS) == MAD_STATUS_READY);
                REQUIRE(card.interrupting());
                write_one(card, MAD_REG_INT_FLAGS, MAD_INT_READY);
                REQUIRE_FALSE(card.interrupting());
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running card that supports 48 kHz only}
 * @WHEN{Its RATE and clocks change}
 * @THEN{CLOCK_LOCK and BAD_RATE follow the contract}
 * @END_SCENARIO
 */
TEST_CASE("Card locks only to clocks at a rate it supports") {
    GIVEN("a running card that supports 48 kHz only") {
        Scheduler scheduler;
        Card card(scheduler, {});
        switch_on(card);
        scheduler.run_for(1s);
        card.set_clocks(true);

        WHEN("no rate has been set") {
            scheduler.run_for(1s);

            THEN("it neither locks nor complains") {
                REQUIRE(read_one(card, MAD_REG_STATUS) == MAD_STATUS_READY);
            }
        }

        WHEN("RATE is written") {
            write_one(card, MAD_REG_RATE, 480);
            REQUIRE(read_one(card, MAD_REG_STATUS) == MAD_STATUS_READY);
            scheduler.run_for(1s);

            THEN("it locks, and loses the lock when RATE is written again") {
                const unsigned locked =
                    MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
                REQUIRE(read_one(card, MAD_REG_STATUS) == locked);
                write_one(card, MAD_REG_RATE, 480);
                REQUIRE(read_one(card, MAD_REG_STATUS) == MAD_STATUS_READY);
            }

            THEN("it loses the lock when the clocks stop") {
                card.set_clocks(false);
                scheduler.run_for(1s);
                REQUIRE(read_one(card, MAD_REG_STATUS) == MAD_STATUS_READY);
            }
        }

        WHEN("RATE is set to one it does not support") {
            write_one(card, MAD_REG_RATE, 960);
            scheduler.run_for(1s);

            THEN("it sets BAD_RATE, and recovers without a reset") {
                const unsigned bad = MAD_STATUS_READY | MAD_STATUS_BAD_RATE;
                REQUIRE(read_one(card, MAD_REG_STATUS) == bad);
                write_one(card, MAD_REG_RATE, 480);
                scheduler.run_for(1s);
                const unsigned locked =
                    MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
                REQUIRE(read_one(card, MAD_REG_STATUS) == locked);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A running card with settings that differ from their reset values}
 * @WHEN{It restarts, hangs, or is told to reset}
 * @THEN{It behaves as real cards do}
 * @END_SCENARIO
 */
TEST_CASE("Card forgets its settings when it restarts") {
    GIVEN("a running card with settings of its own") {
        Scheduler scheduler;
        Card card(scheduler, {.gain = 0x1000});
        switch_on(card);
        scheduler.run_for(1s);
        REQUIRE(card.write(MAD_REG_GAIN_L,
                           std::array<std::uint16_t, 3>{0x2000, 0x3000, 1}));
        REQUIRE(read_one(card, MAD_REG_GAIN_R) == 0x3000);

        WHEN("it restarts by itself") {
            card.restart();

            THEN("it stops answering, then comes back with reset values") {
                REQUIRE_FALSE(card.read(MAD_REG_ID, 1));
                scheduler.run_for(1s);
                REQUIRE(read_one(card, MAD_REG_GAIN_L) == 0x1000);
                REQUIRE(read_one(card, MAD_REG_MUTE) == 0);
            }
        }

        WHEN("the RESET bit is written") {
            write_one(card, MAD_REG_CONTROL, MAD_CONTROL_RESET);
            scheduler.run_for(1s);

            THEN("it has restarted and the bit has cleared itself") {
                REQUIRE(read_one(card, MAD_REG_GAIN_L) == 0x1000);
                REQUIRE(read_one(card, MAD_REG_CONTROL) == MAD_CONTROL_MUTE);
            }
        }

        WHEN("it hangs") {
            card.hang();
            scheduler.run_for(10s);

            THEN("it stays silent until its reset is used") {
                REQUIRE_FALSE(card.read(MAD_REG_ID, 1));
                card.set_reset(true);
                card.set_reset(false);
                scheduler.run_for(1s);
                REQUIRE(card.read(MAD_REG_ID, 1).has_value());
            }
        }

        WHEN("it breaks down") {
            card.break_down();

            THEN("a reset does not bring it back") {
                card.set_reset(true);
                card.set_reset(false);
                scheduler.run_for(10s);
                REQUIRE_FALSE(card.read(MAD_REG_ID, 1));
            }
        }

        WHEN("it is told to shut down") {
            write_one(card, MAD_REG_CONTROL,
                      MAD_CONTROL_MUTE | MAD_CONTROL_SHUTDOWN);
            scheduler.run_for(500ms);

            THEN("it says when power can be removed") {
                const unsigned done = MAD_STATUS_READY | MAD_STATUS_SHUTDOWN_OK;
                REQUIRE(read_one(card, MAD_REG_STATUS) == done);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A card that is not a mixer}
 * @WHEN{Read-only and unimplemented registers are written}
 * @THEN{Nothing changes}
 * @END_SCENARIO
 */
TEST_CASE("Card ignores writes to registers it does not have") {
    GIVEN("a card that is not a mixer") {
        Scheduler scheduler;
        Card card(scheduler, {.id = 7});
        switch_on(card);
        scheduler.run_for(1s);

        WHEN("read-only and unimplemented registers are written") {
            write_one(card, MAD_REG_ID, 8);
            write_one(card, MAD_REG_INPUT_GAIN_1, 8);

            THEN("nothing changes") {
                REQUIRE(read_one(card, MAD_REG_ID) == 7);
                REQUIRE(read_one(card, MAD_REG_INPUT_GAIN_1) == 0);
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::unit
