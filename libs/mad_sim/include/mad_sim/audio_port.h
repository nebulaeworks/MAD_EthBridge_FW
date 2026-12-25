/**
 * @file
 * AudioPort: the audio hardware of one simulated bridge.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "mad_bridge/audio.h"

#include "mad_sim/card.h"
#include "mad_sim/random.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/switch.h"
#include "mad_sim/time.h"

namespace mad::sim {

/**
 * What the port needs to know about its bridge.
 */
struct AudioPortConfig {
    /** The bridge's Ethernet MAC address. */
    mad_bridge_id id{};

    /** What the bridge can do. */
    mad_bridge_abilities abilities{};

    /** The speed of its network link, in bits per second. */
    std::uint64_t speed{};
};

/**
 * Runs the real mad_audio, and plays the part of its hardware: generates the
 * audio clocks, and carries samples between the card and mad_audio. It takes
 * exactly as long over each frame as the bridge says it may, which shows
 * whether the rules allow for that. How long a real bridge takes, and what
 * happens when it can't keep up, has to be found out on hardware.
 */
class AudioPort {
  public:
    /**
     * What the port needs from its bridge.
     */
    struct Hooks {
        /** Sends a frame. */
        std::function<void(Frame)> send;

        /** Says what the shared time is. */
        std::function<mad_shared_time()> shared_time;

        /** Finds the card, or nullptr if there is none. */
        std::function<Card *()> card;
    };

    /**
     * Creates a port with its clocks stopped.
     *
     * @param scheduler The simulated time. Must outlive the port.
     * @param random The source of chance. Must outlive the port.
     * @param config What to know about the bridge.
     * @param hooks What the port needs from it.
     */
    AudioPort(Scheduler &scheduler, Random &random,
              const AudioPortConfig &config, Hooks hooks);

    /** Events refer to the port, so it cannot be copied or moved. */
    AudioPort(const AudioPort &) = delete;

    /**
     * Events refer to the port, so it cannot be copied or moved.
     *
     * @return Nothing.
     */
    AudioPort &operator=(const AudioPort &) = delete;

    /** Forgets everything, as when the bridge loses its power. */
    void reset();

    /**
     * Starts the audio clocks in line with shared time, or stops them. Once
     * they run, they stay as they are, even if shared time jumps.
     *
     * @param running Whether they run.
     * @param rate The sample rate, in units of 100 Hz.
     */
    void set_clocks(bool running, std::uint16_t rate);

    /**
     * Takes a MAD_ACTION_AUDIO_PLAN.
     *
     * @param plan The plan.
     */
    void set_plan(const mad_audio_plan &plan);

    /**
     * Answers a MAD_ACTION_AUDIO_REPORT.
     *
     * @return How the inputs have been doing.
     */
    mad_audio_report take_report();

    /**
     * Takes a frame from the network, if it holds audio.
     *
     * @param frame The frame.
     */
    void receive(const Frame &frame);

  private:
    /**
     * The time of the audio clocks.
     *
     * @return The time, which is the shared time if they do not run.
     */
    [[nodiscard]] mad_shared_time now() const;

    /**
     * Whether the audio clocks run at the rate of the plan. If that has just
     * changed, they still have to be stopped and started again.
     *
     * @return Whether they do.
     */
    [[nodiscard]] bool is_running() const {
        return offset_.has_value() && rate_ != 0 && audio_.plan.rate == rate_;
    }

    /**
     * Runs something at the start of an LRCLK period, unless the clocks are
     * stopped or change first.
     *
     * @param period The number of the period.
     * @param event What to run.
     */
    void at_period(std::uint64_t period, std::function<void()> event);

    /** Starts to capture and to play from the next period on. */
    void restart();

    /**
     * How many samples the next frame still needs.
     *
     * @return The number of samples, or 0 if nothing has to be sent.
     */
    [[nodiscard]] std::uint64_t samples_to_capture() const;

    /** Waits for the samples of the next frame, unless that is happening
     * already, or nothing has to be sent. */
    void await_samples();

    /**
     * Takes samples from the card, and sends the frame that they complete.
     *
     * @param first The number of the first one.
     * @param count How many there are.
     */
    void capture(std::uint64_t first, std::uint64_t count);

    /**
     * Decides how many samples to play next: normally as many as the declared
     * buffering allows.
     *
     * @return The number of samples.
     */
    std::uint64_t next_block();

    /**
     * Gives the card a block of samples for each input.
     *
     * @param first The number of the first period, which is just starting.
     */
    void play(std::uint64_t first);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** The source of chance. */
    Random &random_;

    /** What to know about the bridge. */
    AudioPortConfig config_;

    /** What the port needs from it. */
    Hooks hooks_;

    /** Room for the samples that wait to be played. */
    std::vector<mad_audio_slot> slots_;

    /** The part of the bridge under test. */
    mad_audio audio_{};

    /** What the audio clocks are ahead of simulated time, which wraps round if
     * negative, or std::nullopt if they do not run. */
    std::optional<std::uint64_t> offset_;

    /** The rate that they were started with, in units of 100 Hz. */
    std::uint16_t rate_{};

    /** Whether samples are being captured. */
    bool is_capturing_{};

    /** How many samples are normally played at a time. */
    std::uint64_t block_{};

    /** Rises whenever the audio clocks change, so that events for the old ones
     * can be recognised. */
    std::uint64_t clocks_changed_{};

    /** Rises with each reset, for the same reason. */
    std::uint64_t resets_{};
};

} // namespace mad::sim
