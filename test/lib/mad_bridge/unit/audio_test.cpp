/**
 * @file
 * @test
 * Turning samples into frames and back, and what is said about frames that are
 * late, lost or wrong.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_audio Audio
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The bridge under test. */
constexpr mad_bridge_id own_id{{0x02, 0, 0, 0, 0, 1}};

/** The bridge that sends to it. */
constexpr mad_bridge_id sender_id{{0x02, 0, 0, 0, 0, 2}};

/** The card on that bridge. */
constexpr mad_handle source{0x0102};

/** The delay of the route, in samples. */
constexpr std::uint16_t delay = 19;

/** Samples in each frame. */
constexpr std::uint8_t frame_samples = 6;

/** The sample that is current when a test starts. */
constexpr std::uint64_t start = 48'000'000;

/**
 * The sample that a source sends.
 *
 * @param number Its number.
 * @return The sample, which is never silent.
 */
mad_stereo sample_of(std::uint64_t number) {
    return {static_cast<std::int32_t>(number & 0x7FFF'FFFF), -5};
}

/**
 * The audio of a bridge with two inputs, the first of which has a route.
 */
struct Player {
    /** Room for the samples of both inputs. */
    std::vector<mad_audio_slot> slots{std::vector<mad_audio_slot>(256)};

    /** What it has to do. */
    mad_audio_plan plan{};

    /** The audio under test. */
    mad_audio audio{};

    /** Starts it. */
    Player() {
        const mad_audio_config config{.id = own_id,
                                      .input_count = 2,
                                      .slots_per_input = 128,
                                      .slots = slots.data()};
        mad_audio_start(&audio, &config);
        plan.rate = 480;
        plan.inputs[0] = {.source = source,
                          .bridge = sender_id,
                          .delay = delay,
                          .refused = false,
                          .is_expected = true};
        set_plan(start);
    }

    /**
     * Gives it the plan.
     *
     * @param at The current sample.
     */
    void set_plan(std::uint64_t at) {
        mad_audio_set_plan(&audio, mad_sample_start(at, plan.rate), &plan);
    }

    /**
     * Delivers a frame.
     *
     * @param at The current sample.
     * @param header What the frame says.
     * @param from Who sends it.
     * @param cut How many bytes are missing at its end.
     */
    void hear(std::uint64_t at, const mad_audio_header &header,
              mad_bridge_id from = sender_id, std::size_t cut = 0) {
        std::array<std::uint8_t, 14 + 16 + std::size_t{8} * 255> bytes{};
        const std::size_t size =
            mad_write_audio_header(&header, from, bytes.data());
        for (std::size_t i = 0; i < header.samples; ++i) {
            mad_write_stereo(bytes.data(), i,
                             sample_of(header.first_sample + i));
        }
        mad_audio_receive(&audio, mad_sample_start(at, 480), bytes.data(),
                          size - cut);
    }

    /**
     * Delivers an ordinary frame.
     *
     * @param at The current sample.
     * @param first The number of its first sample.
     */
    void hear(std::uint64_t at, std::uint64_t first) {
        hear(at, {480, MAD_AUDIO_FORMAT, frame_samples, source, first});
    }

    /**
     * Plays one period of the first input.
     *
     * @param period The period.
     * @return The sample.
     */
    [[nodiscard]] mad_stereo play(std::uint64_t period) const {
        mad_stereo sample{};
        mad_audio_play(&audio, 1, period, &sample, 1);
        return sample;
    }

    /**
     * Whether a period of the first input holds the right sample.
     *
     * @param period The period.
     * @return Whether it does.
     */
    [[nodiscard]] bool is_right(std::uint64_t period) const {
        const mad_stereo expected = sample_of(period - delay);
        const mad_stereo sample = play(period);
        return sample.left == expected.left && sample.right == expected.right;
    }

    /**
     * Whether a period of the first input is silent.
     *
     * @param period The period.
     * @return Whether it is.
     */
    [[nodiscard]] bool is_silent(std::uint64_t period) const {
        const mad_stereo sample = play(period);
        return sample.left == 0 && sample.right == 0;
    }

    /**
     * Takes the report about the first input.
     *
     * @param at The current sample.
     * @return The report.
     */
    mad_input_report report(std::uint64_t at) {
        mad_audio_report report{};
        mad_audio_take_report(&audio, mad_sample_start(at, 480), &report);
        REQUIRE(report.count == 1);
        REQUIRE(report.inputs[0].input == 1);
        REQUIRE(report.inputs[0].source.value == source.value);
        return report.inputs[0];
    }
};

} // namespace

/** Sample n starts n divided by the rate after 0, at every rate. */
TEST_CASE("Sample numbers follow the time", "[audio]") {
    const std::uint16_t rate =
        GENERATE(441, 480, 882, 960, 1764, 1920, 3528, 3840);
    // More than the seconds since 1970, which is what PTP counts.
    const std::uint64_t second = 2'000'000'000;
    const std::uint64_t first = second * rate * 100;

    REQUIRE(mad_sample_start(first, rate).ns == second * 1'000'000'000);
    for (std::uint64_t number = first; number < first + 1000; ++number) {
        const mad_shared_time begin = mad_sample_start(number, rate);
        REQUIRE(mad_sample_at(begin, rate) == number);
        REQUIRE(mad_sample_at({begin.ns - 1}, rate) == number - 1);
    }
    REQUIRE(mad_sample_at({second}, 0) == 0);
    REQUIRE(mad_sample_start(second, 0).ns == 0);
}

/** Section 5: the layout of an audio frame. */
TEST_CASE("Samples from the card go into frames", "[audio]") {
    GIVEN("a card whose stream has to be sent in frames of two samples") {
        Player player;
        player.plan.sends_as = {0x0304};
        player.plan.frame_samples = 2;
        player.set_plan(start);

        WHEN("it produces two samples") {
            const std::size_t none =
                mad_audio_capture(&player.audio, 0x0102030405060708, {1, -2});
            const std::size_t size =
                mad_audio_capture(&player.audio, 0x0102030405060709, {3, 4});

            THEN("they are sent once the frame is full") {
                REQUIRE(none == 0);
                const std::vector<std::uint8_t> frame(
                    player.audio.frame, player.audio.frame + size);
                const std::vector<std::uint8_t> expected{
                    0x03, 0x4D, 0x41, 0x44, 0x03, 0x04, // the stream's address
                    0x02, 0,    0,    0,    0,    1,    // the sender
                    0x88, 0xB5,                         // the EtherType
                    1,    1,    0x01, 0xE0, 1,    2,    0x03, 0x04, // header
                    1,    2,    3,    4,    5,    6,    7,    8, // FIRST_SAMPLE
                    0,    0,    0,    1,    0xFF, 0xFF, 0xFF, 0xFE,
                    0,    0,    0,    3,    0,    0,    0,    4};
                REQUIRE(frame == expected);
            }
        }

        WHEN("the sample numbers jump in the middle of a frame") {
            const std::size_t one = mad_audio_capture(&player.audio, 10, {});
            const std::size_t two = mad_audio_capture(&player.audio, 20, {});
            const std::size_t three = mad_audio_capture(&player.audio, 21, {});

            THEN("a new frame begins there") {
                REQUIRE(one == 0);
                REQUIRE(two == 0);
                REQUIRE(three != 0);
                REQUIRE(player.audio.outgoing.first_sample == 20);
            }
        }

        WHEN("the frame size changes in the middle of a frame") {
            const std::size_t one = mad_audio_capture(&player.audio, 10, {});
            player.plan.frame_samples = 1;
            player.set_plan(start);
            const std::size_t two = mad_audio_capture(&player.audio, 11, {});
            const std::size_t three = mad_audio_capture(&player.audio, 12, {});

            THEN("that frame is finished first") {
                REQUIRE(one == 0);
                REQUIRE(two == 14 + 16 + 16);
                REQUIRE(three == 14 + 16 + 8);
            }
        }

        WHEN("the card gets another handle in the middle of a frame") {
            const std::size_t one = mad_audio_capture(&player.audio, 10, {});
            player.plan.sends_as.value = 0x0708;
            player.set_plan(start);
            const std::size_t two = mad_audio_capture(&player.audio, 11, {});
            const std::size_t three = mad_audio_capture(&player.audio, 12, {});

            THEN("a new frame begins, with the new one") {
                REQUIRE(one == 0);
                REQUIRE(two == 0);
                REQUIRE(three != 0);
                REQUIRE(player.audio.outgoing.source.value == 0x0708);
                REQUIRE(player.audio.outgoing.first_sample == 11);
            }
        }

        WHEN("one of its own inputs has its stream") {
            player.plan.inputs[0].source = player.plan.sends_as;
            player.plan.inputs[0].bridge = own_id;
            player.set_plan(start);
            for (std::uint64_t i = start; i < start + 3; ++i) {
                static_cast<void>(
                    mad_audio_capture(&player.audio, i, sample_of(i)));
            }

            THEN("it is played there, once the frame is full") {
                REQUIRE(player.is_right(start + delay));
                REQUIRE(player.is_right(start + delay + 1));
                REQUIRE(player.is_silent(start + delay + 2));
            }
        }

        WHEN("the stream is not needed any more") {
            const std::size_t one = mad_audio_capture(&player.audio, 10, {});
            player.plan.sends_as = {0};
            player.set_plan(start);
            const std::size_t two = mad_audio_capture(&player.audio, 11, {});

            THEN("nothing is sent") {
                REQUIRE(one == 0);
                REQUIRE(two == 0);
            }
        }
    }
}

/** Section 5: sample n appears on DATA_IN in LRCLK period n + D. */
TEST_CASE("Samples are played after the delay of the route", "[audio]") {
    GIVEN("two frames that have arrived") {
        Player player;
        player.hear(start + 6, start);
        player.hear(start + 12, start + 6);

        THEN("every sample is played in its own period, and silence around") {
            REQUIRE(player.is_silent(start + delay - 1));
            for (std::uint64_t i = 0; i < 12; ++i) {
                REQUIRE(player.is_right(start + delay + i));
            }
            REQUIRE(player.is_silent(start + delay + 12));
        }
        THEN("other inputs are silent") {
            const auto input = GENERATE(std::uint8_t{0}, std::uint8_t{2},
                                        std::uint8_t{3}, std::uint8_t{16});
            mad_stereo sample{1, 1};
            mad_audio_play(&player.audio, input, start + delay, &sample, 1);
            REQUIRE(sample.left == 0);
            REQUIRE(sample.right == 0);
        }
        THEN("nothing is wrong") {
            const mad_input_report report = player.report(start + 12);
            REQUIRE(report.status == MAD_INPUT_NORMAL);
            REQUIRE(report.late_count == 0);
            REQUIRE(report.lost_count == 0);
            // The first sample of each frame was due 13 samples later.
            REQUIRE(report.margin_us == 270);
        }

        WHEN("the delay changes") {
            player.plan.inputs[0].delay = delay + 5;
            player.set_plan(start + 12);

            THEN("the same samples are played later") {
                REQUIRE(player.play(start + delay + 5).left ==
                        sample_of(start).left);
            }
        }
        WHEN("the input is given another source") {
            player.plan.inputs[0].source = {0x0999};
            player.set_plan(start + 12);

            THEN("nothing is left of the first one") {
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("the clocks are started again") {
            mad_audio_restart(&player.audio, mad_sample_start(start, 480));

            THEN("nothing is left") {
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("the buffer has been filled again since") {
            player.hear(start + 128, start + 126);

            THEN("old samples are not mistaken for new ones") {
                REQUIRE(player.is_silent(start + delay));
                REQUIRE(player.is_silent(start + 128 + delay + 6));
            }
        }
    }
}

/** Section 6: late frames are counted, and what is left of them is played. */
TEST_CASE("Frames can be late", "[audio]") {
    GIVEN("a card that has been played samples in blocks of six") {
        Player player;
        player.hear(start + 6, start);
        const auto played = [&](std::uint64_t first) {
            mad_audio_played(&player.audio, mad_sample_start(first, 480), first,
                             6);
        };
        played(start + delay - 7);

        WHEN("a frame arrives after half of it was due") {
            played(start + delay - 1);
            played(start + delay + 3);
            player.hear(start + delay + 6, start + 6);

            THEN("the rest is played") {
                REQUIRE(player.is_silent(start + delay + 8));
                REQUIRE(player.is_right(start + delay + 9));
                REQUIRE(player.is_right(start + delay + 11));
            }
            THEN("it is reported") {
                const mad_input_report report =
                    player.report(start + delay + 6);
                REQUIRE(report.status == MAD_INPUT_FRAMES_LATE);
                REQUIRE(report.late_count == 1);
                REQUIRE(report.lost_count == 0);
                REQUIRE(report.margin_us == 0);
            }
            THEN("the count goes on, but the status is about each second") {
                static_cast<void>(player.report(start + delay + 6));
                player.hear(start + delay + 7, start + 12);
                const mad_input_report report =
                    player.report(start + delay + 7);
                REQUIRE(report.status == MAD_INPUT_NORMAL);
                REQUIRE(report.late_count == 1);
            }
        }
        WHEN("a frame arrives just in time for its block") {
            static_cast<void>(player.report(start + delay - 2));
            // The next block begins with period start + delay - 1, and is
            // taken then. The one after that holds the frame's first sample.
            player.hear(start + delay + 1, start + 6);

            THEN("the margin is the time until that is taken") {
                const mad_input_report report =
                    player.report(start + delay + 1);
                REQUIRE(report.status == MAD_INPUT_NORMAL);
                // From period 1 to period 5 after the delay.
                REQUIRE(report.margin_us == 83);
            }
        }
        WHEN("blocks are taken before their time") {
            static_cast<void>(player.report(start + delay - 2));
            // Two periods ahead.
            mad_audio_played(&player.audio,
                             mad_sample_start(start + delay - 3, 480),
                             start + delay - 1, 6);
            player.hear(start + delay + 1, start + 6);

            THEN("the margin is shorter by as much") {
                REQUIRE(player.report(start + delay + 1).margin_us == 41);
            }
        }
        WHEN("the next period to play needs its first sample") {
            played(start + delay);
            player.hear(start + delay + 1, start + 6);

            THEN("it is not late") {
                REQUIRE(player.report(start + delay + 1).late_count == 0);
            }
        }
    }
}

/** Section 6: frames that never arrive are counted. */
TEST_CASE("Frames can be lost", "[audio]") {
    GIVEN("a frame that has arrived") {
        Player player;
        player.hear(start + 6, start);

        WHEN("the next two are missing") {
            player.hear(start + 24, start + 18);

            THEN("they are silent, and counted") {
                REQUIRE(player.is_right(start + delay + 5));
                REQUIRE(player.is_silent(start + delay + 6));
                REQUIRE(player.is_silent(start + delay + 17));
                REQUIRE(player.is_right(start + delay + 18));
                const mad_input_report report = player.report(start + 24);
                REQUIRE(report.status == MAD_INPUT_FRAMES_LOST);
                REQUIRE(report.lost_count == 2);
                REQUIRE(report.late_count == 0);
            }
        }
        WHEN("no more arrive for a second") {
            const mad_input_report first = player.report(start + 6);
            const mad_input_report second = player.report(start + 48'000);

            THEN("all of them are lost, apart from those that may be late") {
                REQUIRE(first.status == MAD_INPUT_NORMAL);
                REQUIRE(second.status == MAD_INPUT_NO_FRAMES);
                REQUIRE(second.lost_count == (48'000 - 960) / 6 - 1);
            }
        }
        WHEN("the source is not expected to send any more") {
            player.plan.inputs[0].is_expected = false;
            player.set_plan(start + 6);
            static_cast<void>(player.report(start + 6));
            const mad_input_report report = player.report(start + 48'000);

            THEN("nothing is lost, but nothing arrives either") {
                REQUIRE(report.status == MAD_INPUT_NO_FRAMES);
                REQUIRE(report.lost_count == 0);
            }
        }
        WHEN("the source stops for a second, as expected") {
            player.plan.inputs[0].is_expected = false;
            player.set_plan(start + 6);
            player.plan.inputs[0].is_expected = true;
            player.set_plan(start + 48'000);
            player.hear(start + 48'006, start + 48'000);

            THEN("nothing is lost") {
                const mad_input_report report = player.report(start + 48'006);
                REQUIRE(report.status == MAD_INPUT_NORMAL);
                REQUIRE(report.lost_count == 0);
            }
        }
        WHEN("the same frame arrives again, after it has been played") {
            mad_audio_played(&player.audio, mad_sample_start(start + 24, 480),
                             start + 24, 6);
            player.hear(start + 25, start);

            THEN("that changes nothing") {
                const mad_input_report report = player.report(start + 25);
                REQUIRE(report.status == MAD_INPUT_NORMAL);
                REQUIRE(report.late_count == 0);
                REQUIRE(report.lost_count == 0);
            }
        }
        WHEN("two others arrive in the wrong order") {
            player.hear(start + 18, start + 12);
            player.hear(start + 19, start + 6);
            player.hear(start + 24, start + 18);

            THEN("both are played, and one counts as lost for a moment") {
                REQUIRE(player.is_right(start + delay + 6));
                REQUIRE(player.is_right(start + delay + 12));
                REQUIRE(player.report(start + 24).lost_count == 1);
            }
        }
    }

    GIVEN("a route from which nothing has ever arrived") {
        Player player;

        THEN("that shows after a moment") {
            REQUIRE(player.report(start + 100).status == MAD_INPUT_NORMAL);
            REQUIRE(player.report(start + 1200).status == MAD_INPUT_NO_FRAMES);
        }

        THEN("everything since the start is lost") {
            // Apart from the last 20 ms.
            REQUIRE(player.report(start + 48'000).lost_count ==
                    (48'000 - 960) / 6);
        }
    }
}

/** Section 5: frames that must not be played are reported, or ignored. */
TEST_CASE("Frames can be wrong", "[audio]") {
    GIVEN("an input that waits for frames") {
        Player player;
        mad_audio_header header{480, MAD_AUDIO_FORMAT, frame_samples, source,
                                start};

        WHEN("one has an unknown format") {
            header.format = 2;
            player.hear(start + 6, header);

            THEN("it is reported, and is not lost") {
                const mad_input_report report = player.report(start + 1200);
                REQUIRE(report.status == MAD_INPUT_UNKNOWN_FORMAT);
                REQUIRE(report.margin_us == 0);
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("one has the wrong rate") {
            header.rate = 960;
            player.hear(start + 6, header);

            THEN("it is reported") {
                REQUIRE(player.report(start + 6).status ==
                        MAD_INPUT_WRONG_RATE);
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("one is more than 10 ms from the current sample") {
            const auto distance = GENERATE(-481, 481);
            header.first_sample =
                start + 6 + static_cast<std::uint64_t>(distance);
            player.hear(start + 6, header);

            THEN("it is reported") {
                REQUIRE(player.report(start + 6).status == MAD_INPUT_OFF_CLOCK);
                REQUIRE(player.is_silent(header.first_sample + delay));
            }
        }
        WHEN("one is so far ahead that there is no room for it") {
            header.first_sample = start + 200;
            player.hear(start + 6, header);

            THEN("it is reported as well") {
                REQUIRE(player.report(start + 6).status == MAD_INPUT_OFF_CLOCK);
            }
        }
        WHEN("some are wrong in several ways") {
            header.first_sample = start + 1000;
            player.hear(start + 6, header);
            header.format = 2;
            player.hear(start + 6, header);
            header.format = MAD_AUDIO_FORMAT;
            header.rate = 960;
            player.hear(start + 6, header);

            THEN("the highest status counts, until the next report") {
                REQUIRE(player.report(start + 6).status ==
                        MAD_INPUT_UNKNOWN_FORMAT);
                REQUIRE(player.report(start + 6).status == MAD_INPUT_NORMAL);
            }
        }
        WHEN("one comes from a bridge that does not have the source") {
            player.hear(start + 6, header, {{0x02, 0, 0, 0, 0, 3}});

            THEN("it is ignored") {
                REQUIRE(player.report(start + 6).status == MAD_INPUT_NORMAL);
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("one comes from a source that is not routed here") {
            header.source = {0x0103};
            player.hear(start + 6, header);

            THEN("it is ignored") { REQUIRE(player.is_silent(start + delay)); }
        }
        WHEN("one is cut short, or has an impossible number of samples") {
            const auto [samples, cut] =
                GENERATE(std::pair{std::uint8_t{6}, std::size_t{1}},
                         std::pair{std::uint8_t{6}, std::size_t{60}},
                         std::pair{std::uint8_t{0}, std::size_t{0}},
                         std::pair{std::uint8_t{7}, std::size_t{0}},
                         std::pair{std::uint8_t{255}, std::size_t{0}});
            header.samples = samples;
            player.hear(start + 6, header, sender_id, cut);

            THEN("it is ignored") {
                REQUIRE(player.is_silent(start + delay));
                REQUIRE(player.report(start + 6).status == MAD_INPUT_NORMAL);
            }
        }
        WHEN("the rate is changing") {
            player.plan.is_changing = true;
            player.set_plan(start);
            player.hear(start + 6, header);

            THEN("nothing is played or reported") {
                REQUIRE(player.is_silent(start + delay));
                REQUIRE(player.report(start + 48'000).status ==
                        MAD_INPUT_NORMAL);
                REQUIRE(player.report(start + 48'000).lost_count == 0);
            }
        }
        WHEN("one does not hold whole base samples") {
            player.plan.rate = 960;
            const std::uint64_t now = 2 * start;
            player.set_plan(now);
            header = {960, MAD_AUDIO_FORMAT, 7, source, now};
            player.hear(start + 3, header);

            THEN("it is ignored") { REQUIRE(player.is_silent(now + delay)); }
        }
        WHEN("the rate has changed since it arrived") {
            player.hear(start + 6, header);
            REQUIRE(player.is_right(start + delay));
            player.plan.rate = 960;
            player.set_plan(start / 2);

            THEN("it is not played") {
                REQUIRE(player.is_silent(start + delay));
            }
        }
        WHEN("the route is refused") {
            player.plan.inputs[0].refused = true;
            player.set_plan(start);
            player.hear(start + 6, header);

            THEN("the input stays silent, and says so") {
                REQUIRE(player.is_silent(start + delay));
                REQUIRE(player.report(start + 6).status == MAD_INPUT_REFUSED);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
