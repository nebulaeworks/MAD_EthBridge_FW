/**
 * @file
 * @test
 * Bridges that speak different protocol versions: which version runs the
 * system, and what becomes of the others.
 */

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

#include "bench.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_versions Versions
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** A version that is older than the library's. */
constexpr std::uint8_t older = MAD_PROTOCOL_VERSION - 1;

/** A version that is newer than the library's. */
constexpr std::uint8_t newer = MAD_PROTOCOL_VERSION + 1;

/** The fault that a card of another version is listed with. */
constexpr std::uint16_t fault = 1U << static_cast<unsigned>(MAD_FAULT_VERSION);

/** Another bridge of another version. */
constexpr mad_bridge_id foreign_id{{0x02, 0, 0, 0, 0, 7}};

/** One more bridge of another version. */
constexpr mad_bridge_id second_foreign_id{{0x02, 0, 0, 0, 0, 8}};

/**
 * Delivers a BRIDGE message of another version, from a bridge with a card.
 *
 * @param bench The bridge under test.
 * @param from Who sends it.
 * @param version Its version.
 * @param is_running Whether startup is complete in the state it holds.
 */
void hear_foreign(Bench &bench, mad_bridge_id from, std::uint8_t version,
                  bool is_running = false) {
    mad_bridge_message message{};
    message.sender = {from, true, is_running, false, false};
    Frame frame(MAD_BRIDGE_FRAME_SIZE);
    mad_write_bridge_frame(&message, frame.data());
    frame[14] = version;
    bench.deliver(frame);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator on its own}
 * @WHEN{It hears bridges of another version}
 * @THEN{The version whose startup is complete runs the system, then the one
 * with the most bridges, then the newer one}
 * @END_SCENARIO
 */
TEST_CASE("Only one version runs the system") {
    GIVEN("a coordinator on its own") {
        Bench bench;
        bench.run_for(3 * second);
        const mad_bridge *bridge = bench.bridge.get();
        REQUIRE(mad_bridge_is_coordinator(bridge));

        WHEN("it hears a bridge of an older version") {
            hear_foreign(bench, foreign_id, older);

            THEN("it goes on") { REQUIRE(mad_bridge_is_coordinator(bridge)); }
        }

        WHEN("it hears a bridge of a newer version") {
            hear_foreign(bench, foreign_id, newer);

            THEN("it stops, and does not take over again") {
                REQUIRE_FALSE(mad_bridge_is_coordinator(bridge));
                for (int i = 0; i < 5; ++i) {
                    bench.run_for(1 * second);
                    hear_foreign(bench, foreign_id, newer);
                    REQUIRE_FALSE(mad_bridge_is_coordinator(bridge));
                }
            }

            THEN("it still announces itself") {
                bench.sent.clear();
                bench.run_for(1100 * ms);
                REQUIRE_FALSE(bench.sent.empty());
                REQUIRE(bench.sent.back()[16] == MAD_MESSAGE_BRIDGE);
            }

            THEN("it takes over once that one has gone") {
                bench.run_for(10 * second);
                REQUIRE(mad_bridge_is_coordinator(bridge));
            }
        }

        WHEN("there are two bridges of its own version and one newer one") {
            bench.hear_card(peer_id, MAD_CAPACITY, own_id);
            hear_foreign(bench, foreign_id, newer);

            THEN("it goes on") { REQUIRE(mad_bridge_is_coordinator(bridge)); }

            THEN("it stops if startup is complete for the newer one") {
                hear_foreign(bench, foreign_id, newer, true);
                REQUIRE_FALSE(mad_bridge_is_coordinator(bridge));
            }

            THEN("it stops if there are as many newer ones") {
                hear_foreign(bench, second_foreign_id, newer);
                REQUIRE_FALSE(mad_bridge_is_coordinator(bridge));
            }
        }

        WHEN("there are more bridges of an older version") {
            hear_foreign(bench, foreign_id, older);
            hear_foreign(bench, second_foreign_id, older);

            THEN("it stops") {
                REQUIRE_FALSE(mad_bridge_is_coordinator(bridge));
            }
        }

        WHEN("there are two others, each of a version of its own") {
            bench.hear_card(peer_id, MAD_CAPACITY, own_id);
            hear_foreign(bench, foreign_id, newer);
            hear_foreign(bench, second_foreign_id, newer + 1);

            THEN("it goes on, because they are not counted together") {
                REQUIRE(mad_bridge_is_coordinator(bridge));
            }
        }
    }

    GIVEN("a bridge that follows a coordinator") {
        Bench bench;
        const auto state = make_state({5, 1, old_id}, 111);
        bench.hear_coordinator(*state);
        REQUIRE(mad_bridge_id_compare(
                    mad_follower_follows(&bench.bridge->coordination.follower),
                    old_id) == 0);

        WHEN("more bridges of another version are running") {
            hear_foreign(bench, foreign_id, newer, true);
            hear_foreign(bench, second_foreign_id, newer, true);
            hear_foreign(bench, peer_id, newer, true);

            THEN("it follows nobody, whatever its coordinator says") {
                bench.hear_announcement(*state);
                REQUIRE(mad_bridge_id_is_none(mad_follower_follows(
                    &bench.bridge->coordination.follower)));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A coordinator}
 * @WHEN{It hears bridges with cards that speak another version}
 * @THEN{Their cards are listed with a fault, if there is room}
 * @END_SCENARIO
 */
TEST_CASE("Cards of another version are reported") {
    GIVEN("a coordinator with one bridge that follows it") {
        Bench bench;
        bench.run_for(3 * second);
        bench.hear_card(peer_id, MAD_CAPACITY, own_id);

        WHEN("it hears a bridge of an older version") {
            hear_foreign(bench, foreign_id, older);
            bench.run_for(200 * ms);

            THEN("its card is listed with a fault") {
                const mad_state_card *entry =
                    mad_state_find_card(&bench.held(), foreign_id);
                REQUIRE(entry != nullptr);
                REQUIRE(entry->present);
                REQUIRE_FALSE(entry->ready);
                REQUIRE(entry->faults == fault);
            }

            THEN("the fault goes once the bridge speaks the same version") {
                bench.hear_card(foreign_id, MAD_CAPACITY, own_id);
                bench.run_for(200 * ms);
                const mad_state_card *entry =
                    mad_state_find_card(&bench.held(), foreign_id);
                REQUIRE(entry != nullptr);
                REQUIRE(entry->ready);
                REQUIRE(entry->faults == 0);
                REQUIRE(entry->card.id == 0x0042);
            }
        }
    }

    GIVEN("a coordinator with a CAPACITY of 1, with room for one more card") {
        Bench bench(1);
        bench.run_for(3 * second);
        for (std::uint8_t i = 0; i < 15; ++i) {
            bench.hear_card({{0x02, 0, 0, 0, 2, i}}, 1, own_id);
        }
        bench.run_for(200 * ms);
        REQUIRE(bench.held().card_count == 15);
        REQUIRE((bench.held().host_status & MAD_HOST_FULL) == 0);

        WHEN("it hears two bridges of an older version") {
            hear_foreign(bench, foreign_id, older);
            bench.run_for(200 * ms);
            hear_foreign(bench, second_foreign_id, older);
            bench.run_for(200 * ms);

            THEN("one card is listed, and HOST_STATUS shows the other") {
                const mad_state &state = bench.held();
                REQUIRE(state.card_count == 16);
                REQUIRE(mad_state_find_card(&state, foreign_id) != nullptr);
                REQUIRE(mad_state_find_card(&state, second_foreign_id) ==
                        nullptr);
                REQUIRE((state.host_status & MAD_HOST_FULL) != 0);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
