/**
 * @file
 * @test
 * Recording: whether it tells what an input has received. The audio tests rely
 * on it to notice anything that is wrong.
 */

#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

namespace mad::sim::test::unit {

/**
 * @defgroup mad_sim_test_unit_recording Recording
 * @ingroup mad_sim_test_unit
 * @{
 */

namespace {

/** The card that sends. */
constexpr std::uint16_t card = 0x0701;

/** The first period that is recorded. */
constexpr std::uint64_t begin = 1000;

/**
 * Records the samples of the card with a delay of 19.
 *
 * @param recording Where to.
 * @param first The first period.
 * @param count How many periods.
 */
void add_audio(Recording &recording, std::uint64_t first, std::uint64_t count) {
    for (std::uint64_t i = first; i < first + count; ++i) {
        recording.add({}, i, numbered_sample(card, i - 19), true);
    }
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{A recording of one card's samples}
 * @WHEN{Something changes for a single sample}
 * @THEN{It shows as a run of its own, so nothing goes unnoticed}
 * @END_SCENARIO
 */
TEST_CASE("A recording shows every change") {
    GIVEN("a recording of ten samples from one card") {
        Recording recording;
        add_audio(recording, begin, 10);
        const std::vector<Run> &runs = recording.runs();
        REQUIRE(runs.size() == 1);
        REQUIRE(runs[0].kind == Run::Kind::audio);
        REQUIRE(runs[0].card == card);
        REQUIRE(runs[0].delay == 19);
        REQUIRE(runs[0].is_heard);
        REQUIRE(runs[0].first == begin);
        REQUIRE(runs[0].count == 10);
        const std::uint64_t next = begin + 10;

        WHEN("there is a sample of silence") {
            recording.add({}, next, {}, true);
            add_audio(recording, next + 1, 5);

            THEN("it is between the others") {
                REQUIRE(runs.size() == 3);
                REQUIRE(runs[1].kind == Run::Kind::silence);
                REQUIRE(runs[1].count == 1);
                REQUIRE(runs[2].count == 5);
            }
        }

        WHEN("a sample is repeated, and the rest are one later") {
            recording.add({}, next, numbered_sample(card, next - 20), true);

            THEN("the delay is different") {
                REQUIRE(runs.size() == 2);
                REQUIRE(runs[1].delay == 20);
            }
        }

        WHEN("a sample is from another card") {
            recording.add({}, next, numbered_sample(card + 1, next - 19), true);

            THEN("the card is different") {
                REQUIRE(runs.size() == 2);
                REQUIRE(runs[1].card == card + 1);
            }
        }

        WHEN("a sample is damaged, or the card is muted") {
            recording.add({}, next, {.left = 1, .right = 2}, true);
            recording.add({}, next + 1, numbered_sample(card, next - 18),
                          false);

            THEN("it is noise, or not heard") {
                REQUIRE(runs.size() == 3);
                REQUIRE(runs[1].kind == Run::Kind::noise);
                REQUIRE(runs[2].kind == Run::Kind::audio);
                REQUIRE_FALSE(runs[2].is_heard);
            }
        }

        WHEN("the clocks skip a period") {
            add_audio(recording, next + 1, 5);

            THEN("a new run starts, although the delay is the same") {
                REQUIRE(runs.size() == 2);
                REQUIRE(runs[1].delay == 19);
                REQUIRE(runs[1].first == next + 1);
            }
        }
    }

    GIVEN("sample numbers that no longer fit in 32 bits") {
        Recording recording;
        add_audio(recording, (std::uint64_t{1} << 32U) - 5, 40);

        THEN("the delay stays the same") {
            REQUIRE(recording.runs().size() == 1);
            REQUIRE(recording.runs()[0].delay == 19);
        }
    }
}

/** @} */

} // namespace mad::sim::test::unit
