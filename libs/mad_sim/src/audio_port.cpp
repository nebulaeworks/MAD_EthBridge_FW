#include "mad_sim/audio_port.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <span>
#include <utility>

#include "mad_bridge/rates.h"

namespace mad::sim {

namespace {

/**
 * How many slots an input needs.
 *
 * @param abilities What the bridge can do.
 * @return The samples in its longest delay and one more frame.
 */
std::size_t slots_for(const mad_bridge_abilities &abilities) {
    constexpr std::uint64_t us_per_hundred_hz = 10'000;
    const std::uint64_t rate = mad_rates_highest(abilities.rates);
    return abilities.max_delay_us * rate / us_per_hundred_hz + 1 +
           MAD_AUDIO_SAMPLES_MAX;
}

} // namespace

/**
 *
 */
AudioPort::AudioPort(Scheduler &scheduler, Random &random,
                     const AudioPortConfig &config, Hooks hooks)
    : scheduler_(scheduler), random_(random), config_(config),
      hooks_(std::move(hooks)),
      slots_(config.abilities.inputs * slots_for(config.abilities)) {
    reset();
}

/**
 *
 */
void AudioPort::reset() {
    ++resets_;
    ++clocks_changed_;
    offset_.reset();
    is_capturing_ = false;
    const mad_audio_config audio_config{.id = config_.id,
                                        .input_count = config_.abilities.inputs,
                                        .slots_per_input =
                                            slots_for(config_.abilities),
                                        .slots = slots_.data()};
    mad_audio_start(&audio_, &audio_config);
}

/**
 *
 */
void AudioPort::set_clocks(bool running, std::uint16_t rate) {
    offset_.reset();
    rate_ = rate;
    if (running) {
        offset_ = hooks_.shared_time().ns -
                  static_cast<std::uint64_t>(
                      scheduler_.now().time_since_epoch().count());
        mad_audio_restart(&audio_, now());
    }
    restart();
}

/**
 *
 */
void AudioPort::set_plan(const mad_audio_plan &plan) {
    const bool has_new_rate = plan.rate != audio_.plan.rate;
    mad_audio_set_plan(&audio_, now(), &plan);
    if (has_new_rate) {
        restart();
    } else if (is_running()) {
        await_samples();
    }
}

/**
 *
 */
mad_audio_report AudioPort::take_report() {
    mad_audio_report report{};
    mad_audio_take_report(&audio_, now(), &report);
    return report;
}

/**
 *
 */
void AudioPort::receive(const Frame &frame) {
    mad_ethernet_frame ethernet;
    mad_audio_header header;
    if (!mad_read_ethernet(frame.data(), frame.size(), &ethernet) ||
        ethernet.ethertype != MAD_ETHERTYPE ||
        !mad_read_audio_header(ethernet.payload, ethernet.payload_size,
                               &header)) {
        return;
    }
    const std::chrono::microseconds wait(config_.abilities.receive_time_us);
    scheduler_.after(wait, [this, frame, resets = resets_] {
        if (resets == resets_) {
            mad_audio_receive(&audio_, now(), frame.data(), frame.size());
        }
    });
}

/**
 *
 */
mad_shared_time AudioPort::now() const {
    if (!offset_) {
        return hooks_.shared_time();
    }
    return {static_cast<std::uint64_t>(
                scheduler_.now().time_since_epoch().count()) +
            *offset_};
}

/**
 *
 */
void AudioPort::at_period(std::uint64_t period, std::function<void()> event) {
    const std::uint64_t start = mad_sample_start(period, audio_.plan.rate).ns;
    const Duration delay(
        static_cast<Duration::rep>(std::max(start, now().ns) - now().ns));
    scheduler_.after(
        delay, [this, changed = clocks_changed_, event = std::move(event)] {
            if (changed == clocks_changed_) {
                event();
            }
        });
}

/**
 *
 */
void AudioPort::restart() {
    ++clocks_changed_;
    is_capturing_ = false;
    if (is_running()) {
        await_samples();
        const std::uint64_t next = mad_sample_at(now(), audio_.plan.rate) + 1;
        at_period(next, [this, next] { play(next); });
    }
}

/**
 *
 */
std::uint64_t AudioPort::samples_to_capture() const {
    if (audio_.plan.sends_as.value == 0) {
        return 0;
    }
    return audio_.filled != 0 ? audio_.outgoing.samples - audio_.filled
                              : audio_.plan.frame_samples;
}

/**
 * @internal
 * Every bridge begins its frames with the same samples, as it would if they
 * were counted from 0. Frames from all of them then arrive together, which is
 * the hardest case for the network.
 */
void AudioPort::await_samples() {
    const std::uint64_t count = samples_to_capture();
    if (is_capturing_ || count == 0) {
        return;
    }
    is_capturing_ = true;
    const std::uint64_t current = mad_sample_at(now(), audio_.plan.rate);
    const std::uint64_t first = (current / count + 1) * count;
    at_period(first + count, [this, first, count] { capture(first, count); });
}

/**
 *
 */
void AudioPort::capture(std::uint64_t first, std::uint64_t count) {
    const Card *card = hooks_.card();
    for (std::uint64_t i = 0; i < count; ++i) {
        const mad_stereo sample =
            card != nullptr ? card->data_out(first + i) : mad_stereo{};
        const std::size_t size = mad_audio_capture(&audio_, first + i, sample);
        if (size == 0) {
            continue;
        }
        const std::span bytes(audio_.frame);
        const Duration wait =
            std::chrono::microseconds(config_.abilities.send_time_us) -
            time_on_wire(size, config_.speed);
        scheduler_.after(
            std::max(wait, Duration::zero()),
            [this, resets = resets_,
             frame = Frame(bytes.begin(),
                           bytes.begin() + static_cast<std::ptrdiff_t>(size))] {
                if (resets == resets_) {
                    hooks_.send(frame);
                }
            });
    }
    const std::uint64_t next = first + count;
    const std::uint64_t more = samples_to_capture();
    is_capturing_ = more != 0;
    if (is_capturing_) {
        at_period(next + more, [this, next, more] { capture(next, more); });
    }
}

/**
 * @internal
 * Before the first frame of a stream, its size is not known yet. When the size
 * of a block changes, the first one has any length, because the hardware would
 * not line blocks up with frames either.
 */
std::uint64_t AudioPort::next_block() {
    const std::uint64_t base = mad_rate_multiple(audio_.plan.rate);
    std::uint64_t smallest = MAD_FRAME_SIZE_MAX * base;
    for (std::size_t i = 0; i < config_.abilities.inputs; ++i) {
        if (audio_.plan.inputs[i].source.value != 0) {
            smallest = std::min<std::uint64_t>(smallest,
                                               audio_.inputs[i].frame_samples);
        }
    }
    const std::uint64_t size = std::min<std::uint64_t>(
        MAD_AUDIO_SAMPLES_MAX,
        std::max(base, smallest * config_.abilities.receive_frames));
    const bool is_same = std::exchange(block_, size) == size;
    return is_same ? size : 1 + random_.below(size);
}

/**
 *
 */
void AudioPort::play(std::uint64_t first) {
    std::array<mad_stereo, MAD_AUDIO_SAMPLES_MAX> samples{};
    const std::uint64_t count = next_block();
    Card *card = hooks_.card();
    for (std::uint8_t input = 1; input <= config_.abilities.inputs; ++input) {
        mad_audio_play(&audio_, input, first, samples.data(), count);
        for (std::uint64_t i = 0; card != nullptr && i < count; ++i) {
            card->data_in(input, first + i, samples.at(i));
        }
    }
    mad_audio_played(&audio_, now(), first, count);
    at_period(first + count, [this, next = first + count] { play(next); });
}

} // namespace mad::sim
