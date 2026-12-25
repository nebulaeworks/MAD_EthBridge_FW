/**
 * @file
 * A bridge's audio: it turns the samples from the card into frames, and the
 * frames from other bridges into samples for the card. Sections 5 and 6 of the
 * transport specification have the rules.
 *
 * It shares nothing with mad_bridge, which only tells it what to do, with
 * MAD_ACTION_AUDIO_PLAN. The two can therefore run on different cores. All
 * calls for one mad_audio have to come from the same thread.
 *
 * Times are those of the audio clocks: the LRCLK period for sample n starts n
 * divided by the sample rate after 0. That is PTP time, except while the clocks
 * are out of line with it.
 *
 * A plan can have a new rate while the clocks still run at the old one. Until
 * they are started again, capture and play nothing, and give the card silence.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/audio_frame.h"
#include "mad_bridge/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Inputs that a card can have. */
constexpr size_t MAD_INPUTS_MAX = 15;

/**
 * What INPUT_STATUS can say about an input. If several apply, the highest
 * counts.
 */
typedef enum mad_input_status : uint8_t {
    /** It receives normally, or nothing is routed to it. */
    MAD_INPUT_NORMAL = 0,

    /** Some frames are missing. */
    MAD_INPUT_FRAMES_LOST = 1,

    /** Some frames arrive too late. */
    MAD_INPUT_FRAMES_LATE = 2,

    /** No frames arrive. */
    MAD_INPUT_NO_FRAMES = 3,

    /** The sample numbers do not match the clock. */
    MAD_INPUT_OFF_CLOCK = 4,

    /** The frames have the wrong rate. */
    MAD_INPUT_WRONG_RATE = 5,

    /** The frames have an unknown format. */
    MAD_INPUT_UNKNOWN_FORMAT = 6,

    /** The route has been refused. */
    MAD_INPUT_REFUSED = 7
} mad_input_status;

/**
 * Where an input gets its samples.
 */
typedef struct mad_audio_route {
    /** The card that sends them, or 0 for none. */
    mad_handle source;

    /** The bridge that this card is on. */
    mad_bridge_id bridge;

    /** The delay, in samples. */
    uint16_t delay;

    /** Whether the route has been refused. */
    bool refused;

    /** Whether the source should be sending. If not, no frames are lost. */
    bool is_expected;
} mad_audio_route;

/**
 * What a bridge's audio has to do.
 */
typedef struct mad_audio_plan {
    /** The sample rate, in units of 100 Hz, or 0 if there is none yet. */
    uint16_t rate;

    /** Whether the rate is changing. Nothing is received until that is over. */
    bool is_changing;

    /** The handle of the bridge's own card if its stream has to be sent, or
     * 0. */
    mad_handle sends_as;

    /** Stereo samples in each frame that is sent. */
    uint8_t frame_samples;

    /** The routes to the bridge's own card, from input 1. */
    mad_audio_route inputs[MAD_INPUTS_MAX];
} mad_audio_plan;

/**
 * How one input has been doing.
 */
typedef struct mad_input_report {
    /** Which input, 1-15. */
    uint8_t input;

    /** A mad_input_status, since the report before. */
    uint8_t status;

    /** The card that its samples come from. */
    mad_handle source;

    /** Running count of frames that were too late. */
    uint16_t late_count;

    /** Running count of frames that never arrived. */
    uint16_t lost_count;

    /** The least time that was left when a frame became ready to play, in
     * microseconds, since the report before. 0 if any was late, or none
     * arrived. */
    uint16_t margin_us;
} mad_input_report;

/**
 * How every input that has a route has been doing.
 */
typedef struct mad_audio_report {
    /** Entries in use in inputs. */
    uint8_t count;

    /** The inputs. */
    mad_input_report inputs[MAD_INPUTS_MAX];
} mad_audio_report;

/**
 * Room for one sample that waits to be played.
 */
typedef struct mad_audio_slot {
    /** The number of the sample. */
    uint64_t number;

    /** The sample. */
    mad_stereo sample;
} mad_audio_slot;

/**
 * What a bridge's audio needs to know before it starts.
 */
typedef struct mad_audio_config {
    /** The bridge's Ethernet MAC address. */
    mad_bridge_id id;

    /** How many inputs it provides, 0-15. */
    uint8_t input_count;

    /** How many slots each input has. They have to hold the samples of
     * MAX_DELAY and one more frame, at the highest rate. */
    size_t slots_per_input;

    /** The slots, input_count times as many as each has. They have to last as
     * long as the mad_audio. */
    mad_audio_slot *slots;
} mad_audio_config;

/**
 * What is known about one input.
 */
typedef struct mad_audio_input {
    /** The number of the sample that has to arrive next. */
    uint64_t next;

    /** Whether that is known. */
    bool has_next;

    /** Whether it follows a frame that has arrived. */
    bool is_following;

    /** Samples in the last frame that arrived, or 0. */
    uint8_t frame_samples;

    /** Running count of frames that were too late. */
    uint16_t late_count;

    /** Running count of frames that never arrived. */
    uint16_t lost_count;

    /** Since when it has been observed for the next report. */
    mad_shared_time since;

    /** Whether any frame has arrived since then. */
    bool has_arrived;

    /** Whether any has been late. */
    bool has_late;

    /** Whether any has been lost. */
    bool has_lost;

    /** Why a frame was not played, or MAD_INPUT_NORMAL. */
    mad_input_status rejection;

    /** The least time that was left, in nanoseconds. */
    uint64_t margin;
} mad_audio_input;

/**
 * A bridge's audio. Read its fields freely, but change them only through the
 * functions below.
 */
typedef struct mad_audio {
    /** What it was started with. */
    mad_audio_config config;

    /** What it has to do. */
    mad_audio_plan plan;

    /** The next LRCLK period to play, or 0 if none has been played since the
     * clocks were started. */
    uint64_t next_period;

    /** How many periods are played at a time. */
    uint64_t block;

    /** How many periods ahead of time that happens. */
    uint64_t lead;

    /** The inputs. */
    mad_audio_input inputs[MAD_INPUTS_MAX];

    /** What the frame that is being filled says about itself. */
    mad_audio_header outgoing;

    /** Samples in that frame so far. */
    uint8_t filled;

    /** The frame. */
    uint8_t frame[MAD_AUDIO_FRAME_MAX];
} mad_audio;

/**
 * The sample whose LRCLK period is in progress.
 *
 * @param time The time.
 * @param rate The sample rate, in units of 100 Hz.
 * @return Its number, or 0 if there is no rate.
 */
[[nodiscard]] uint64_t mad_sample_at(mad_shared_time time, uint16_t rate);

/**
 * When the LRCLK period of a sample starts.
 *
 * @param number The number of the sample.
 * @param rate The sample rate, in units of 100 Hz.
 * @return The time, rounded up to whole nanoseconds, or 0 if there is no rate.
 */
[[nodiscard]] mad_shared_time mad_sample_start(uint64_t number, uint16_t rate);

/**
 * Starts with nothing to send or receive.
 *
 * @param audio The audio to set up.
 * @param config What it needs to know.
 */
void mad_audio_start(mad_audio *audio, const mad_audio_config *config);

/**
 * Forgets every sample, because the audio clocks have been started. Call it
 * whenever MAD_ACTION_CARD_CLOCKS does that.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 */
void mad_audio_restart(mad_audio *audio, mad_shared_time now);

/**
 * Says what to do from now on.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 * @param plan What to do, from MAD_ACTION_AUDIO_PLAN.
 */
void mad_audio_set_plan(mad_audio *audio, mad_shared_time now,
                        const mad_audio_plan *plan);

/**
 * Takes a sample from the card's DATA_OUT. Every one has to be given, in order.
 * The card's own inputs that its stream is routed to get it from here.
 *
 * @param audio The audio.
 * @param number The number of the LRCLK period in which it appeared.
 * @param sample The sample.
 * @return How many bytes of mad_audio::frame to send now, or 0 if the frame
 * is not full yet. The next call may overwrite it.
 */
[[nodiscard]] size_t mad_audio_capture(mad_audio *audio, uint64_t number,
                                       mad_stereo sample);

/**
 * Takes a frame that has arrived. mad_bridge_receive() has to be told about it
 * as well.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 * @param bytes The Ethernet frame, without its checksum.
 * @param size How many bytes it has.
 */
void mad_audio_receive(mad_audio *audio, mad_shared_time now,
                       const uint8_t *bytes, size_t size);

/**
 * Finds the samples for an input. Anything that has not arrived is silence.
 *
 * @param audio The audio.
 * @param input Which input, from 1.
 * @param first The LRCLK period of the first sample.
 * @param samples Where to put them.
 * @param count How many there are.
 */
void mad_audio_play(const mad_audio *audio, uint8_t input, uint64_t first,
                    mad_stereo *samples, size_t count);

/**
 * Notes that all inputs have been played up to some period, so that frames for
 * it are late from now on.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 * @param first The first of the LRCLK periods that have just been played.
 * @param count How many there were.
 */
void mad_audio_played(mad_audio *audio, mad_shared_time now, uint64_t first,
                      size_t count);

/**
 * Says how the inputs have been doing since this was last called.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 * @param report Where to put that.
 */
void mad_audio_take_report(mad_audio *audio, mad_shared_time now,
                           mad_audio_report *report);

#ifdef __cplusplus
}
#endif
