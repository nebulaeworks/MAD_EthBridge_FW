/**
 * @file
 * @test
 * One bridge, driven by hand: when it sends, what it hears, and how it
 * brings up its card.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_bridge Bridge
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** One millisecond, in nanoseconds. */
constexpr std::uint64_t ms = 1'000'000;

/** One second, in nanoseconds. */
constexpr std::uint64_t second = 1000 * ms;

/** The bridge under test. */
constexpr mad_bridge_id own_id{{0x02, 0, 0, 0, 0, 1}};

/** Another bridge. */
constexpr mad_bridge_id other_id{{0x02, 0, 0, 0, 0, 2}};

/**
 * The common registers of a card that is READY.
 *
 * @param contract The contract version it follows.
 * @return The registers, from address 0.
 */
std::array<std::uint16_t, MAD_COMMON_REGISTERS>
ready_card(std::uint16_t contract = MAD_VERSION_CODE(2, 0, 0)) {
    std::array<std::uint16_t, MAD_COMMON_REGISTERS> registers{};
    registers[MAD_REG_ID / 2] = 0x0042;
    registers[MAD_REG_STATUS / 2] = MAD_STATUS_READY;
    registers[MAD_REG_CONTROL / 2] = MAD_CONTROL_MUTE;
    registers[MAD_REG_CONTRACT / 2] = contract;
    return registers;
}

/**
 * A bridge with its own time, which records what it asks for.
 */
struct Bench {
    /** The bridge under test. */
    mad_bridge bridge{};

    /** The time, in nanoseconds. */
    std::uint64_t now{};

    /** When each BRIDGE frame was sent. */
    std::vector<std::uint64_t> sent;

    /** The last BRIDGE frame sent. */
    std::vector<std::uint8_t> last_frame;

    /** Everything it asked for that concerns its card, in order. */
    std::vector<mad_card_action> card_actions;

    /**
     * Starts the bridge.
     *
     * @param seed Its seed.
     * @param capacity The capacity it is given.
     */
    explicit Bench(std::uint64_t seed = 1, std::uint8_t capacity = 0) {
        mad_bridge_config config{own_id, seed, {}};
        config.abilities.capacity = capacity;
        REQUIRE(mad_bridge_start(&bridge, sizeof bridge, {now}, &config) ==
                &bridge);
    }

    /** Collects everything the bridge asks for now. */
    void collect() {
        mad_action action;
        while (mad_bridge_poll(&bridge, {now}, &action)) {
            constexpr std::size_t message = 16;
            if (action.kind == MAD_ACTION_AUDIO_PLAN ||
                action.kind == MAD_ACTION_AUDIO_REPORT) {
                continue;
            }
            if (action.kind == MAD_ACTION_CARD) {
                card_actions.push_back(action.card);
            } else if (action.frame.bytes[message] == MAD_MESSAGE_BRIDGE) {
                sent.push_back(now);
                last_frame.assign(action.frame.bytes,
                                  action.frame.bytes + action.frame.size);
            }
        }
    }

    /**
     * Lets time pass, waking the bridge only when it asks to be.
     *
     * @param duration How long, in nanoseconds.
     */
    void run_for(std::uint64_t duration) {
        const std::uint64_t end = now + duration;
        collect();
        while (mad_bridge_next_poll(&bridge).ns <= end) {
            now = mad_bridge_next_poll(&bridge).ns;
            collect();
        }
        now = end;
    }

    /**
     * Answers the read that the bridge last asked for.
     *
     * @param values The registers.
     */
    void answer(const std::uint16_t *values) {
        REQUIRE_FALSE(card_actions.empty());
        REQUIRE(card_actions.back().kind == MAD_CARD_ACTION_READ);
        card_actions.clear();
        mad_bridge_card_done(&bridge, {now}, true, values);
    }

    /** Lets the read that the bridge last asked for fail. */
    void miss() {
        REQUIRE_FALSE(card_actions.empty());
        REQUIRE(card_actions.back().kind == MAD_CARD_ACTION_READ);
        card_actions.clear();
        mad_bridge_card_done(&bridge, {now}, false, nullptr);
    }

    /**
     * Delivers a BRIDGE frame from another bridge.
     *
     * @param version Its protocol version.
     */
    void hear_other(std::uint8_t version = 1) {
        mad_bridge_message message{};
        message.sender.id = other_id;
        message.sender.has_card = true;
        message.status = 0x1234;
        std::array<std::uint8_t, MAD_BRIDGE_FRAME_SIZE> frame{};
        mad_write_bridge_frame(&message, frame.data());
        frame[14] = version;
        mad_bridge_receive(&bridge, {now}, frame.data(), frame.size());
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A bridge whose link comes up, with many different seeds}
 * @WHEN{Ten seconds pass in which nothing changes}
 * @THEN{It announces itself within 10 ms, then once a second at a time that
 * depends on the seed}
 * @END_SCENARIO
 */
TEST_CASE("A bridge announces itself at once and then every second") {
    GIVEN("a bridge whose link comes up, with many different seeds") {
        std::set<std::uint64_t> phases;
        for (std::uint64_t seed = 0; seed < 50; ++seed) {
            CAPTURE(seed);
            Bench bench(seed);
            bench.run_for(500 * ms);
            REQUIRE(bench.sent.empty());
            mad_bridge_set_link(&bench.bridge, {bench.now}, true);
            const std::uint64_t up = bench.now;

            // It hears no other bridge, so it becomes coordinator after 2 s
            // and says so. Nothing changes after that.
            bench.run_for(3 * second);
            REQUIRE(bench.sent.front() < up + 10 * ms);
            REQUIRE(mad_bridge_is_coordinator(&bench.bridge));
            bench.sent.clear();
            bench.run_for(10 * second);

            REQUIRE(bench.sent.size() == 10);
            for (std::size_t i = 1; i < bench.sent.size(); ++i) {
                REQUIRE(bench.sent[i] - bench.sent[i - 1] == 1 * second);
            }
            phases.insert(bench.sent.back() / (100 * ms) % 10);
        }

        WHEN("ten seconds have passed for each with nothing changing") {
            THEN("their regular messages are spread over the whole second") {
                REQUIRE(phases.size() == 10);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Bridges that are given different capacities}
 * @WHEN{They announce themselves}
 * @THEN{None declares more than there is memory for, or nothing}
 * @END_SCENARIO
 */
TEST_CASE("A bridge declares a capacity that it has memory for") {
    GIVEN("bridges that are given different capacities") {
        struct Pair {
            std::uint8_t given;
            std::uint8_t declared;
        };
        for (const auto [given, declared] :
             {Pair{0, MAD_CAPACITY}, Pair{1, 1},
              Pair{MAD_CAPACITY + 1, MAD_CAPACITY}, Pair{255, MAD_CAPACITY}}) {
            CAPTURE(given);
            Bench bench(1, given);

            WHEN("the one with " + std::to_string(given) + " starts") {
                mad_bridge_set_link(&bench.bridge, {bench.now}, true);
                bench.run_for(10 * ms);

                THEN("it declares what it can work with") {
                    REQUIRE(bench.last_frame.at(22 + 55) == declared);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that hears another one}
 * @WHEN{The other falls silent}
 * @THEN{It counts as present until 3 s after it was last heard}
 * @END_SCENARIO
 */
TEST_CASE("A silent bridge is missing after three seconds") {
    GIVEN("a bridge that hears another one") {
        Bench bench;
        bench.hear_other();
        const mad_peer *peer = mad_peers_get(&bench.bridge.peers, other_id);
        REQUIRE(peer != nullptr);
        REQUIRE(peer->present);
        REQUIRE(peer->message.status == 0x1234);

        WHEN("the other falls silent") {
            THEN("it counts as present until 3 s after it was last heard") {
                bench.run_for(3 * second - 1 * ms);
                REQUIRE(peer->present);
                bench.run_for(1 * ms);
                REQUIRE_FALSE(peer->present);
                REQUIRE(peer->message.status == 0x1234);
            }

            THEN("any frame from it counts, even one that is not for MAD") {
                bench.run_for(2 * second);
                std::array<std::uint8_t, 60> ptp{
                    0x01, 0x1B, 0x19, 0, 0, 0, 0x02, 0, 0, 0, 0, 2, 0x88, 0xF7};
                mad_bridge_receive(&bench.bridge, {bench.now}, ptp.data(),
                                   ptp.size());
                bench.run_for(2 * second);
                REQUIRE(peer->present);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge}
 * @WHEN{Frames arrive that it should not learn a bridge from}
 * @THEN{It knows of no other bridge}
 * @END_SCENARIO
 */
TEST_CASE("Frames that are not proper announcements add no bridge") {
    GIVEN("a bridge") {
        Bench bench;
        mad_bridge_message message{};
        message.sender.id = other_id;
        std::array<std::uint8_t, MAD_BRIDGE_FRAME_SIZE> frame{};
        mad_write_bridge_frame(&message, frame.data());

        WHEN("frames arrive that it should not learn a bridge from") {
            AND_WHEN("one is its own") {
                message.sender.id = own_id;
                mad_write_bridge_frame(&message, frame.data());
                mad_bridge_receive(&bench.bridge, {0}, frame.data(),
                                   frame.size());
            }
            AND_WHEN("one has the wrong LENGTH") {
                frame[21] = 133;
                mad_bridge_receive(&bench.bridge, {0}, frame.data(),
                                   frame.size());
            }
            AND_WHEN("one is cut short") {
                mad_bridge_receive(&bench.bridge, {0}, frame.data(),
                                   frame.size() - 1);
            }
            AND_WHEN("one names a different sender") {
                frame[27] = 3;
                mad_bridge_receive(&bench.bridge, {0}, frame.data(),
                                   frame.size());
            }
            AND_WHEN("one has another EtherType") {
                frame[13] = 0xB6;
                mad_bridge_receive(&bench.bridge, {0}, frame.data(),
                                   frame.size());
            }

            THEN("it knows of no other bridge") {
                REQUIRE(bench.bridge.peers.count == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that speaks another version of the protocol}
 * @WHEN{It is heard}
 * @THEN{Its ID and flags are known but nothing else}
 * @END_SCENARIO
 */
TEST_CASE("Only the start is read from a bridge of another version") {
    GIVEN("a bridge that speaks another version of the protocol") {
        Bench bench;

        WHEN("it is heard") {
            bench.hear_other(2);

            THEN("its ID and flags are known but nothing else") {
                const mad_peer *peer =
                    mad_peers_get(&bench.bridge.peers, other_id);
                REQUIRE(peer != nullptr);
                REQUIRE(peer->present);
                REQUIRE(peer->version == 2);
                REQUIRE(peer->message.sender.has_card);
                REQUIRE(peer->message.status == 0);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge with a card just plugged in}
 * @WHEN{The card answers and is READY}
 * @THEN{It was powered and released from reset first, and is announced
 * within 10 ms}
 * @END_SCENARIO
 */
TEST_CASE("A card is powered and reset and then identified") {
    GIVEN("a bridge with a card just plugged in") {
        Bench bench;
        mad_bridge_set_link(&bench.bridge, {0}, true);
        bench.run_for(2 * second);
        mad_bridge_set_card_present(&bench.bridge, {bench.now}, true);
        const std::uint64_t plugged_in = bench.now;
        bench.collect();
        REQUIRE(bench.card_actions.size() == 1);
        REQUIRE(bench.card_actions[0].kind == MAD_CARD_ACTION_POWER);
        REQUIRE(bench.card_actions[0].on);

        while (bench.card_actions.size() < 3) {
            bench.now = mad_bridge_next_poll(&bench.bridge).ns;
            bench.collect();
        }
        REQUIRE(bench.now >= plugged_in + 10 * ms);
        REQUIRE(bench.card_actions[1].kind == MAD_CARD_ACTION_RESET);
        REQUIRE_FALSE(bench.card_actions[1].on);
        REQUIRE(bench.card_actions[2].kind == MAD_CARD_ACTION_READ);

        WHEN("the card answers and is READY") {
            bench.answer(ready_card().data());
            const std::uint64_t answered = bench.now;
            bench.run_for(10 * ms);

            THEN("it is announced within 10 ms") {
                REQUIRE(bench.bridge.card.phase == MAD_CARD_RUNNING);
                REQUIRE(bench.sent.back() >= answered);
                mad_bridge_message message{};
                REQUIRE(mad_read_bridge_message(bench.last_frame.data() + 22,
                                                134, &message));
                REQUIRE(message.sender.has_card);
                REQUIRE(message.card.id == 0x0042);
                REQUIRE(message.status == MAD_STATUS_READY);
                REQUIRE(message.faults == 0);
            }

            THEN("a change of SIGNAL waits for the next regular message") {
                bench.run_for(500 * ms);
                auto registers = ready_card();
                registers[MAD_REG_STATUS / 2] |= MAD_STATUS_SIGNAL;
                bench.answer(registers.data());
                REQUIRE(bench.bridge.announcing.change_due.ns == MAD_NEVER);
                REQUIRE(bench.bridge.card.status ==
                        (MAD_STATUS_READY | MAD_STATUS_SIGNAL));
            }

            THEN("a restart too quick to see in STATUS is still noticed") {
                const auto restarts = bench.bridge.card.restarts;
                bench.run_for(500 * ms);
                auto registers = ready_card();
                registers[MAD_REG_INT_FLAGS / 2] = MAD_INT_READY;
                bench.answer(registers.data());
                REQUIRE(bench.bridge.card.restarts == restarts + 1);

                bench.collect();
                REQUIRE(bench.card_actions.size() == 1);
                REQUIRE(bench.card_actions[0].kind == MAD_CARD_ACTION_WRITE);
                REQUIRE(bench.card_actions[0].address == MAD_REG_INT_FLAGS);
                REQUIRE(bench.card_actions[0].count == 1);
                REQUIRE(bench.card_actions[0].values[0] == MAD_INT_READY);
            }

            THEN("one read that fails is only tried again") {
                const auto restarts = bench.bridge.card.restarts;
                bench.run_for(500 * ms);
                bench.miss();
                REQUIRE(bench.card_actions.empty());
                bench.run_for(10 * ms);
                REQUIRE(bench.bridge.card.faults == 0);
                REQUIRE(bench.bridge.card.status == MAD_STATUS_READY);
                bench.answer(ready_card().data());

                // The next failures are counted from nothing again.
                bench.run_for(500 * ms);
                bench.miss();
                bench.run_for(10 * ms);
                bench.miss();
                bench.run_for(10 * ms);
                bench.answer(ready_card().data());
                REQUIRE(bench.bridge.card.phase == MAD_CARD_RUNNING);
                REQUIRE(bench.bridge.card.faults == 0);
                REQUIRE(bench.bridge.card.restarts == restarts);
            }

            THEN("three in a row are a fault, and it is reset for 10 ms") {
                bench.run_for(500 * ms);
                bench.miss();
                bench.run_for(10 * ms);
                bench.miss();
                bench.run_for(10 * ms);
                bench.miss();
                REQUIRE(bench.bridge.card.faults == 1 << MAD_FAULT_NO_ANSWER);
                REQUIRE(bench.bridge.card.status == 0);

                bench.run_for(10 * ms - 1);
                REQUIRE(bench.card_actions.size() == 1);
                REQUIRE(bench.card_actions[0].kind == MAD_CARD_ACTION_RESET);
                REQUIRE(bench.card_actions[0].on);
                bench.run_for(1);
                REQUIRE(bench.card_actions.size() == 3);
                REQUIRE(bench.card_actions[1].kind == MAD_CARD_ACTION_RESET);
                REQUIRE_FALSE(bench.card_actions[1].on);

                bench.answer(ready_card().data());
                REQUIRE(bench.bridge.card.phase == MAD_CARD_RUNNING);
                REQUIRE(bench.bridge.card.faults == 0);
            }

            THEN("removing it cuts its power and forgets it") {
                bench.card_actions.clear();
                mad_bridge_set_card_present(&bench.bridge, {bench.now}, false);
                bench.collect();
                REQUIRE(bench.card_actions.size() == 1);
                REQUIRE(bench.card_actions[0].kind == MAD_CARD_ACTION_POWER);
                REQUIRE_FALSE(bench.card_actions[0].on);
                REQUIRE(bench.bridge.card.identity.id == 0);
            }
        }

        WHEN("the card follows an unsupported contract") {
            bench.answer(ready_card(MAD_VERSION_CODE(3, 0, 0)).data());

            THEN("fault 4 is reported") {
                REQUIRE(bench.bridge.card.faults == 1 << MAD_FAULT_VERSION);
            }
        }

        WHEN("the card is swapped while a read is unfinished") {
            mad_bridge_set_card_present(&bench.bridge, {bench.now}, false);
            mad_bridge_set_card_present(&bench.bridge, {bench.now}, true);
            bench.answer(ready_card().data());
            bench.collect();

            THEN("the late answer is ignored and the new card is reset") {
                REQUIRE(bench.bridge.card.phase == MAD_CARD_POWERING);
                REQUIRE(bench.bridge.card.identity.id == 0);
                REQUIRE(bench.card_actions.size() == 2);
                REQUIRE_FALSE(bench.card_actions[0].on);
                REQUIRE(bench.card_actions[1].on);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Memory for a bridge}
 * @WHEN{A bridge is started in it}
 * @THEN{It is there, if the memory is large enough and suitably aligned}
 * @END_SCENARIO
 */
TEST_CASE("A bridge only starts in memory that suits it") {
    GIVEN("memory for a bridge") {
        alignas(std::max_align_t) std::array<std::byte, 2 * sizeof(mad_bridge)>
            memory{};
        const mad_bridge_config config{own_id, 1, {}};
        const std::size_t size = mad_bridge_size();
        REQUIRE(size >= sizeof(mad_bridge));
        REQUIRE(size <= memory.size());

        WHEN("a bridge is started in it") {
            mad_bridge *bridge =
                mad_bridge_start(memory.data(), size, {0}, &config);

            THEN("it is there") {
                REQUIRE(static_cast<void *>(bridge) == memory.data());
                REQUIRE(
                    mad_bridge_id_is_none(mad_bridge_get_view(bridge).follows));
            }
        }

        WHEN("there is not enough") {
            THEN("no bridge is started") {
                REQUIRE(mad_bridge_start(memory.data(), size - 1, {0},
                                         &config) == nullptr);
                REQUIRE(mad_bridge_start(nullptr, size, {0}, &config) ==
                        nullptr);
            }
        }

        WHEN("it is not aligned") {
            THEN("no bridge is started") {
                REQUIRE(mad_bridge_start(memory.data() + 1, size, {0},
                                         &config) == nullptr);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that is alone, and one that hears another}
 * @WHEN{They are asked what they see}
 * @THEN{They say who coordinates, and what they have heard}
 * @END_SCENARIO
 */
TEST_CASE("A bridge says what it sees without showing what it is made of") {
    GIVEN("a bridge that is alone") {
        Bench bench;
        REQUIRE_FALSE(mad_bridge_hears(&bench.bridge, other_id));
        REQUIRE(mad_bridge_heard_from(&bench.bridge, other_id) == nullptr);

        WHEN("it has run for long enough") {
            bench.run_for(10 * second);

            THEN("it coordinates by itself") {
                const mad_bridge_view view = mad_bridge_get_view(&bench.bridge);
                REQUIRE(view.is_coordinator);
                REQUIRE(mad_bridge_id_compare(view.follows, own_id) == 0);
                REQUIRE_FALSE(view.is_cut_off);
            }
        }
    }

    GIVEN("a bridge that hears another one") {
        Bench bench;
        bench.hear_other();
        REQUIRE(mad_bridge_hears(&bench.bridge, other_id));
        REQUIRE(mad_bridge_heard_from(&bench.bridge, other_id)->status ==
                0x1234);

        WHEN("the other falls silent") {
            bench.run_for(3 * second);

            THEN("it is missing, but what it said is still known") {
                REQUIRE_FALSE(mad_bridge_hears(&bench.bridge, other_id));
                REQUIRE(
                    mad_bridge_heard_from(&bench.bridge, other_id)->status ==
                    0x1234);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
