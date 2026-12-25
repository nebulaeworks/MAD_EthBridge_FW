/**
 * @file
 * Numbered samples, and a Recording of those that an input has received.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "mad_bridge/audio_frame.h"

#include "mad_sim/time.h"

namespace mad::sim {

/**
 * The sample that a simulated card sends in one LRCLK period. It says which
 * card it is from and which period, so that whoever receives it can tell how
 * long it took.
 *
 * @param card The card's ID.
 * @param period The number of the period.
 * @return The sample, which is never silence.
 */
mad_stereo numbered_sample(std::uint16_t card, std::uint64_t period);

/**
 * Some LRCLK periods in a row in which an input received the same thing.
 */
struct Run {
    /** What it received. */
    enum class Kind : std::uint8_t {
        /** Digital silence. */
        silence,

        /** The samples of one card, all with the same delay. */
        audio,

        /** Something that no card has sent. */
        noise
    };

    /** What it received. */
    Kind kind{};

    /** The ID of the card that the samples are from. */
    std::uint16_t card{};

    /** How many periods after they were sent they arrived. */
    std::uint32_t delay{};

    /** Whether the card that received them was playing. */
    bool is_heard{};

    /** When the first period started. */
    Time from;

    /** The number of the first period. */
    std::uint64_t first{};

    /** How many periods there are. */
    std::uint64_t count{};
};

/**
 * Everything that one input has received, in order.
 */
class Recording {
  public:
    /**
     * Adds a sample.
     *
     * @param now The current time.
     * @param period The number of the LRCLK period.
     * @param sample The sample.
     * @param is_heard Whether the card is playing.
     */
    void add(Time now, std::uint64_t period, mad_stereo sample, bool is_heard);

    /**
     * What has been received since the recording was last cleared.
     *
     * @return The runs, in order. The next one starts whenever anything
     * changes, or the clocks have been stopped.
     */
    [[nodiscard]] const std::vector<Run> &runs() const { return runs_; }

    /** Starts afresh. */
    void clear() { runs_.clear(); }

  private:
    /** The runs. */
    std::vector<Run> runs_;
};

} // namespace mad::sim
