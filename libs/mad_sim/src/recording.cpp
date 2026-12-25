#include "mad_sim/recording.h"

#include <bit>

namespace mad::sim {

namespace {

/** What the lower half of the left channel holds in every numbered sample. */
constexpr std::uint32_t mark = 0x4D41;

} // namespace

/**
 *
 */
mad_stereo numbered_sample(std::uint16_t card, std::uint64_t period) {
    return {.left =
                std::bit_cast<std::int32_t>(std::uint32_t{card} << 16U | mark),
            .right = std::bit_cast<std::int32_t>(
                static_cast<std::uint32_t>(period & UINT32_MAX))};
}

/**
 *
 */
void Recording::add(Time now, std::uint64_t period, mad_stereo sample,
                    bool is_heard) {
    const auto left = std::bit_cast<std::uint32_t>(sample.left);
    const auto right = std::bit_cast<std::uint32_t>(sample.right);
    Run run{.is_heard = is_heard, .from = now, .first = period, .count = 1};
    if (left == 0 && right == 0) {
        run.kind = Run::Kind::silence;
    } else if ((left & UINT16_MAX) == mark) {
        run.kind = Run::Kind::audio;
        run.card = static_cast<std::uint16_t>(left >> 16U);
        run.delay = static_cast<std::uint32_t>(period & UINT32_MAX) - right;
    } else {
        run.kind = Run::Kind::noise;
    }

    if (!runs_.empty()) {
        Run &last = runs_.back();
        if (last.kind == run.kind && last.card == run.card &&
            last.delay == run.delay && last.is_heard == run.is_heard &&
            last.first + last.count == period) {
            ++last.count;
            return;
        }
    }
    runs_.push_back(run);
}

} // namespace mad::sim
