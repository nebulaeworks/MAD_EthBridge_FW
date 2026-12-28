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
#include <catch2/generators/catch_generators.hpp>

#include "contract/host_registers.h"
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

/**
 * @START_SCENARIO
 * @GIVEN{A controller card with two commands}
 * @WHEN{The Host carries them out}
 * @THEN{It shows one at a time, and raises an interrupt for each}
 * @END_SCENARIO
 */
TEST_CASE("Card shows the commands in its mailbox one at a time") {
    GIVEN("a controller card with a read and a write") {
        Scheduler scheduler;
        Card card(scheduler, {.id = 7, .caps = MAD_CAP_HID});
        std::vector<bool> levels;
        card.on_interrupt([&] { levels.push_back(card.interrupting()); });
        card.set_power(true);
        card.set_reset(false);
        scheduler.run_for(1s);
        write_one(card, MAD_REG_INT_FLAGS, 0xFFFF);
        levels.clear();
        card.give_command({.target = 0x0701,
                           .address = MAD_REG_GAIN_L,
                           .is_read = true,
                           .count = 2,
                           .values = {}});
        card.give_command({.target = 0x0008,
                           .address = MAD_REG_INT_FLAGS,
                           .values = {0x0123}});

        THEN("it shows the first") {
            REQUIRE(levels == std::vector{true});
            REQUIRE(card.mailbox().waiting() == 2);
            REQUIRE(read_one(card, MAD_REG_INT_FLAGS) == MAD_INT_MAILBOX);
            const std::vector<std::uint16_t> shown{MAD_MAILBOX_PENDING, 0x0701,
                                                   MAD_REG_GAIN_L, 2,
                                                   MAD_OPCODE_READ};
            REQUIRE(card.read(MAD_REG_MBOX_STATUS, 5) == shown);
        }

        WHEN("the Host has completed the first") {
            write_one(card, MAD_REG_INT_FLAGS, MAD_INT_MAILBOX);
            REQUIRE(card.write(MAD_REG_MBOX_DATA_1,
                               std::array<std::uint16_t, 2>{0x1111, 0x2222}));
            write_one(card, MAD_REG_MBOX_RESULT, 0);
            write_one(card, MAD_REG_MBOX_STATUS, MAD_MAILBOX_COMPLETE);
            scheduler.run_for(1ms);

            THEN("it has the result, and shows the second") {
                REQUIRE(levels == std::vector{true, false, true});
                REQUIRE(card.mailbox().waiting() == 1);
                REQUIRE(card.mailbox().replies().size() == 1);
                REQUIRE(card.mailbox().replies()[0].values ==
                        std::vector<std::uint16_t>{0x1111, 0x2222});
                REQUIRE(read_one(card, MAD_REG_MBOX_STATUS) ==
                        MAD_MAILBOX_PENDING);
                REQUIRE(read_one(card, MAD_REG_MBOX_DATA_1) == 0x0123);
            }
        }

        WHEN("it restarts") {
            card.restart();
            scheduler.run_for(1s);

            THEN("its commands are gone") {
                REQUIRE(card.mailbox().waiting() == 0);
                REQUIRE(read_one(card, MAD_REG_MBOX_STATUS) ==
                        MAD_MAILBOX_EMPTY);
            }
        }

        WHEN("the Host writes an event") {
            REQUIRE(card.write(MAD_REG_EVENT_TYPE,
                               std::array<std::uint16_t, 3>{
                                   MAD_EVENT_CARD_INTERRUPT, 0x0701, 0x0010}));

            THEN("it is on record") {
                REQUIRE(card.mailbox().events().size() == 1);
                const MailboxEvent &event = card.mailbox().events()[0];
                REQUIRE(event.type == MAD_EVENT_CARD_INTERRUPT);
                REQUIRE(event.card == 0x0701);
                REQUIRE(event.flags == 0x0010);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A card that is a source and a sink}
 * @WHEN{It is playing, muted, disabled or without clocks}
 * @THEN{It only sends samples while it is playing, and records whether it was}
 * @END_SCENARIO
 */
TEST_CASE("Card only sends samples while it is playing") {
    GIVEN("a source that has been set up and enabled") {
        constexpr std::uint16_t id = 0x0701;
        Scheduler scheduler;
        Card card(scheduler, {.id = id,
                              .caps = MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK,
                              .input_count = 0x0202});
        switch_on(card);
        scheduler.run_for(1s);
        write_one(card, MAD_REG_RATE, 480);
        card.set_clocks(true);
        scheduler.run_for(1s);
        write_one(card, MAD_REG_MUTE, 0);
        write_one(card, MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
        REQUIRE(card.is_heard());

        WHEN("nothing changes") {
            const mad_stereo sample = card.data_out(100);
            card.data_in(2, 119, sample);

            THEN("it sends numbered samples, and records what it receives") {
                REQUIRE(sample.left == numbered_sample(id, 100).left);
                REQUIRE(sample.right == numbered_sample(id, 100).right);
                REQUIRE(card.recording(1).runs().empty());
                REQUIRE(card.recording(2).runs().size() == 1);
                const Run &run = card.recording(2).runs()[0];
                REQUIRE(run.delay == 19);
                REQUIRE(run.is_heard);
                REQUIRE(run.from == scheduler.now());
            }
        }

        WHEN("it is muted, disabled, or its clocks stop") {
            const auto how = GENERATE(0, 1, 2);
            if (how == 0) {
                write_one(card, MAD_REG_MUTE, 3);
            } else if (how == 1) {
                write_one(card, MAD_REG_CONTROL, 0);
            } else {
                card.set_clocks(false);
                scheduler.run_for(1s);
            }
            card.data_in(1, 119, numbered_sample(id, 100));

            THEN("it sends silence, and what it receives is not heard") {
                REQUIRE_FALSE(card.is_heard());
                REQUIRE(card.data_out(100).left == 0);
                REQUIRE(card.data_out(100).right == 0);
                REQUIRE_FALSE(card.recording(1).runs()[0].is_heard);
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::unit
