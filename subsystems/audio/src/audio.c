#include "audio/audio.h"

#include <string.h>

#include "base/time_units.h"
#include "contract/rates.h"
#include "wire/bytes.h"

/** Sample rates are in units of this many Hz. */
static constexpr uint64_t RATE_UNIT = 100;

/** One microsecond, in nanoseconds. */
static constexpr uint64_t US = 1000;

/** Frames whose first sample is further than this from the current one are not
 * played. */
static constexpr uint64_t CLOCK_LIMIT = 10 * MAD_MS;

/** A frame that has not arrived this long after its first sample is lost. */
static constexpr uint64_t LOSS_LIMIT = 20 * MAD_MS;

/** The number in a slot that holds no sample. */
static constexpr uint64_t NO_SAMPLE = UINT64_MAX;

/** What an input has if no frame has arrived. */
static constexpr uint64_t NO_MARGIN = UINT64_MAX;

/**
 * How many samples start in some time.
 *
 * @param ns The time, in nanoseconds.
 * @param rate The sample rate, in units of 100 Hz.
 * @return The number of samples.
 */
static uint64_t samples_in(uint64_t ns, uint16_t rate) {
    const uint64_t hz = rate * RATE_UNIT;
    return ns / MAD_SECOND * hz + ns % MAD_SECOND * hz / MAD_SECOND;
}

/**
 *
 */
uint64_t mad_sample_at(mad_shared_time time, uint16_t rate) {
    return samples_in(time.ns, rate);
}

/**
 *
 */
mad_shared_time mad_sample_start(uint64_t number, uint16_t rate) {
    const uint64_t hz = rate * RATE_UNIT;
    mad_shared_time start = {};
    if (hz != 0) {
        start.ns =
            number / hz * MAD_SECOND + (number % hz * MAD_SECOND + hz - 1) / hz;
    }
    return start;
}

/**
 * The slot that a sample belongs in.
 *
 * @param audio The audio.
 * @param at The input, from 0.
 * @param number The number of the sample.
 * @return The slot.
 */
static mad_audio_slot *slot_of(const mad_audio *audio, size_t at,
                               uint64_t number) {
    const size_t count = audio->config.slots_per_input;
    return &audio->config.slots[at * count + (size_t)(number % count)];
}

/**
 * Begins to observe an input for the next report.
 *
 * @param input The input.
 * @param now The time of the audio clocks.
 */
static void observe(mad_audio_input *input, mad_shared_time now) {
    input->since = now;
    input->has_arrived = false;
    input->has_late = false;
    input->has_lost = false;
    input->rejection = MAD_INPUT_NORMAL;
    input->margin = NO_MARGIN;
}

/**
 * Forgets an input's samples and what was expected of it. The counts go on.
 *
 * @param audio The audio.
 * @param at The input, from 0.
 * @param now The time of the audio clocks.
 */
static void clear_input(mad_audio *audio, size_t at, mad_shared_time now) {
    mad_audio_input *input = &audio->inputs[at];
    input->has_next = false;
    input->is_following = false;
    input->frame_samples = 0;
    observe(input, now);
    for (size_t i = 0; i < audio->config.slots_per_input; ++i) {
        slot_of(audio, at, i)->number = NO_SAMPLE;
    }
}

/**
 *
 */
void mad_audio_start(mad_audio *audio, const mad_audio_config *config) {
    const mad_shared_time begin = {};
    memset(audio, 0, sizeof *audio);
    audio->config = *config;
    if (audio->config.input_count > MAD_INPUTS_MAX) {
        audio->config.input_count = MAD_INPUTS_MAX;
    }
    mad_audio_restart(audio, begin);
}

/**
 *
 */
void mad_audio_restart(mad_audio *audio, mad_shared_time now) {
    audio->filled = 0;
    audio->next_period = 0;
    audio->block = 1;
    audio->lead = 0;
    for (size_t i = 0; i < audio->config.input_count; ++i) {
        clear_input(audio, i, now);
    }
}

/**
 * Whether two routes carry the same stream.
 *
 * @param a The first route.
 * @param b The second route.
 * @return Whether they do.
 */
static bool same_stream(const mad_audio_route *a, const mad_audio_route *b) {
    return a->source.value == b->source.value && a->refused == b->refused &&
           mad_bridge_id_compare(a->bridge, b->bridge) == 0;
}

/**
 * @internal
 * Samples are kept by their own number, not by when they are played. A change
 * of delay therefore needs nothing done, and never mixes up samples.
 */
void mad_audio_set_plan(mad_audio *audio, mad_shared_time now,
                        const mad_audio_plan *plan) {
    const mad_audio_plan before = audio->plan;
    audio->plan = *plan;
    if (before.rate != plan->rate || before.is_changing != plan->is_changing) {
        mad_audio_restart(audio, now);
    }
    if (before.sends_as.value != plan->sends_as.value) {
        audio->filled = 0;
    }
    for (size_t i = 0; i < audio->config.input_count; ++i) {
        const mad_audio_route *route = &plan->inputs[i];
        if (!same_stream(route, &before.inputs[i])) {
            clear_input(audio, i, now);
        } else if (route->is_expected != before.inputs[i].is_expected) {
            audio->inputs[i].has_next = false;
            audio->inputs[i].is_following = false;
        }
    }
}

/**
 * Begins a frame, if there is anything to send.
 *
 * @param audio The audio.
 * @param number The number of its first sample.
 * @return Whether there is.
 */
static bool begin_frame(mad_audio *audio, uint64_t number) {
    const mad_audio_plan *plan = &audio->plan;
    audio->filled = 0;
    if (plan->sends_as.value == 0 || plan->frame_samples == 0 ||
        plan->frame_samples > MAD_AUDIO_SAMPLES_MAX) {
        return false;
    }
    audio->outgoing.rate = plan->rate;
    audio->outgoing.format = MAD_AUDIO_FORMAT;
    audio->outgoing.samples = plan->frame_samples;
    audio->outgoing.source = plan->sends_as;
    audio->outgoing.first_sample = number;
    return true;
}

/**
 * @internal
 * The card's own inputs can have its own stream, but a switch never sends a
 * frame back to where it came from. They get it from here instead.
 */
size_t mad_audio_capture(mad_audio *audio, uint64_t number, mad_stereo sample) {
    const bool continues =
        audio->filled > 0 && audio->plan.sends_as.value != 0 &&
        number == audio->outgoing.first_sample + audio->filled;
    if (!continues && !begin_frame(audio, number)) {
        return 0;
    }
    mad_write_stereo(audio->frame, audio->filled, sample);
    if (++audio->filled < audio->outgoing.samples) {
        return 0;
    }
    audio->filled = 0;
    const size_t size = mad_write_audio_header(&audio->outgoing,
                                               audio->config.id, audio->frame);
    mad_audio_receive(audio, mad_sample_start(number + 1, audio->plan.rate),
                      audio->frame, size);
    return size;
}

/**
 * Adds to a running count, which returns to 0 after the largest number.
 *
 * @param count The count.
 * @param more How many to add.
 */
static void add(uint16_t *count, uint64_t more) {
    *count = (uint16_t)((*count + more) & UINT16_MAX);
}

/**
 * Counts the frames that are missing before some sample.
 *
 * @param input The input.
 * @param until The number of that sample.
 * @param frame_samples Samples in each frame.
 */
static void count_lost(mad_audio_input *input, uint64_t until,
                       uint64_t frame_samples) {
    const uint64_t frames =
        (until - input->next + frame_samples - 1) / frame_samples;
    add(&input->lost_count, frames);
    input->has_lost = true;
    input->next += frames * frame_samples;
}

/**
 * Notes that a frame can't be played. Those that are missing around it are not
 * lost, because their numbers mean nothing.
 *
 * @param input The input.
 * @param current The number of the current sample.
 * @param status Why it can't.
 */
static void reject(mad_audio_input *input, uint64_t current,
                   mad_input_status status) {
    input->has_next = true;
    input->next = current;
    input->is_following = false;
    if (status > input->rejection) {
        input->rejection = status;
    }
}

/**
 * Whether the sample numbers of a frame make sense at this moment. There also
 * has to be room for it, next to every sample that is still to be played.
 *
 * @param audio The audio.
 * @param route The route that the frame is for.
 * @param header The frame's header.
 * @param current The number of the current sample.
 * @return Whether they do.
 */
static bool is_on_clock(const mad_audio *audio, const mad_audio_route *route,
                        const mad_audio_header *header, uint64_t current) {
    const uint64_t first = header->first_sample;
    const uint64_t limit = samples_in(CLOCK_LIMIT, header->rate);
    const uint64_t distance =
        first > current ? first - current : current - first;
    if (distance > limit) {
        return false;
    }
    const uint64_t period =
        audio->next_period != 0 ? audio->next_period : current;
    const uint64_t oldest = period > route->delay ? period - route->delay : 0;
    return first + header->samples <= oldest + audio->config.slots_per_input;
}

/**
 * How much time was left when a frame became ready to play.
 *
 * @param audio The audio.
 * @param now The time of the audio clocks.
 * @param due The LRCLK period of its first sample.
 * @return The time in nanoseconds, or 0 if it is late.
 */
static uint64_t time_left(const mad_audio *audio, mad_shared_time now,
                          uint64_t due) {
    if (due < audio->next_period) {
        return 0;
    }
    // Periods are taken a whole block at a time. This one is at or after
    // next_period, which is never less than lead.
    const uint64_t taken = due - (due - audio->next_period) % audio->block;
    const mad_shared_time end =
        mad_sample_start(taken - audio->lead, audio->plan.rate);
    return end.ns > now.ns ? end.ns - now.ns : 0;
}

/**
 * Reads one sample of an audio frame.
 *
 * @param payload The payload of the Ethernet frame, which must hold it.
 * @param index Which sample, from 0.
 * @return The sample.
 */
static mad_stereo read_stereo(const uint8_t *payload, size_t index) {
    const uint8_t *at =
        payload + MAD_AUDIO_HEADER_SIZE + index * MAD_STEREO_SIZE;
    const mad_stereo sample = {(int32_t)mad_get_u32(at),
                               (int32_t)mad_get_u32(at + 4)};
    return sample;
}

/**
 * Keeps the samples of a frame that can still be played.
 *
 * @param audio The audio.
 * @param at The input, from 0.
 * @param header The frame's header.
 * @param payload Its payload.
 */
static void keep_samples(mad_audio *audio, size_t at,
                         const mad_audio_header *header,
                         const uint8_t *payload) {
    const uint16_t delay = audio->plan.inputs[at].delay;
    for (size_t i = 0; i < header->samples; ++i) {
        const uint64_t number = header->first_sample + i;
        if (number + delay >= audio->next_period) {
            mad_audio_slot *slot = slot_of(audio, at, number);
            slot->number = number;
            slot->sample = read_stereo(payload, i);
        }
    }
}

/**
 * Takes a frame for one input.
 *
 * @param audio The audio.
 * @param at The input, from 0.
 * @param now The time of the audio clocks.
 * @param header The frame's header.
 * @param frame The frame.
 */
static void take_frame(mad_audio *audio, size_t at, mad_shared_time now,
                       const mad_audio_header *header,
                       const mad_ethernet_frame *frame) {
    const mad_audio_route *route = &audio->plan.inputs[at];
    mad_audio_input *input = &audio->inputs[at];
    const uint64_t current = mad_sample_at(now, audio->plan.rate);
    if (header->format != MAD_AUDIO_FORMAT) {
        reject(input, current, MAD_INPUT_UNKNOWN_FORMAT);
        return;
    }
    if (header->rate != audio->plan.rate) {
        reject(input, current, MAD_INPUT_WRONG_RATE);
        return;
    }
    const uint8_t multiple = mad_rate_multiple(header->rate);
    if (header->samples == 0 || multiple == 0 ||
        header->samples % multiple != 0 ||
        header->samples > MAD_FRAME_SIZE_MAX * multiple ||
        frame->payload_size <
            MAD_AUDIO_HEADER_SIZE + header->samples * MAD_STEREO_SIZE) {
        return;
    }
    if (!is_on_clock(audio, route, header, current)) {
        reject(input, current, MAD_INPUT_OFF_CLOCK);
        return;
    }
    const uint64_t first = header->first_sample;
    if (slot_of(audio, at, first)->number == first) {
        // It is a copy of one that has arrived already.
        return;
    }

    if (input->is_following && first > input->next) {
        count_lost(input, first, header->samples);
    }
    if (!input->is_following || first + header->samples > input->next) {
        input->next = first + header->samples;
    }
    input->has_next = true;
    input->is_following = true;
    input->frame_samples = header->samples;
    input->has_arrived = true;

    const uint64_t due = first + route->delay;
    if (due < audio->next_period) {
        add(&input->late_count, 1);
        input->has_late = true;
    }
    const uint64_t left = time_left(audio, now, due);
    input->margin = left < input->margin ? left : input->margin;
    keep_samples(audio, at, header, frame->payload);
}

/**
 *
 */
void mad_audio_receive(mad_audio *audio, mad_shared_time now,
                       const uint8_t *bytes, size_t size) {
    mad_ethernet_frame frame;
    mad_audio_header header;
    if (audio->plan.rate == 0 || audio->plan.is_changing ||
        !mad_read_ethernet(bytes, size, &frame) ||
        frame.ethertype != MAD_ETHERTYPE ||
        !mad_read_audio_header(frame.payload, frame.payload_size, &header) ||
        header.source.value == 0) {
        return;
    }
    for (size_t i = 0; i < audio->config.input_count; ++i) {
        const mad_audio_route *route = &audio->plan.inputs[i];
        if (!route->refused && route->source.value == header.source.value &&
            mad_bridge_id_compare(route->bridge, frame.source) == 0) {
            take_frame(audio, i, now, &header, &frame);
        }
    }
}

/**
 *
 */
void mad_audio_play(const mad_audio *audio, uint8_t input, uint64_t first,
                    mad_stereo *samples, size_t count) {
    const mad_stereo silence = {};
    const bool exists = input >= 1 && input <= audio->config.input_count;
    for (size_t i = 0; i < count; ++i) {
        samples[i] = silence;
        const uint64_t period = first + i;
        const uint16_t delay = exists ? audio->plan.inputs[input - 1].delay : 0;
        if (exists && period >= delay) {
            const uint64_t number = period - delay;
            const mad_audio_slot *slot = slot_of(audio, input - 1U, number);
            samples[i] = slot->number == number ? slot->sample : silence;
        }
    }
}

/**
 *
 */
void mad_audio_played(mad_audio *audio, mad_shared_time now, uint64_t first,
                      size_t count) {
    const uint64_t current = mad_sample_at(now, audio->plan.rate);
    audio->next_period = first + count;
    audio->block = count > 0 ? count : 1;
    audio->lead = first > current ? first - current : 0;
}

/**
 * Counts the frames of an input that have not arrived for so long that they
 * never will.
 *
 * @param input The input.
 * @param now The time of the audio clocks.
 * @param rate The sample rate, in units of 100 Hz.
 */
static void find_lost(mad_audio_input *input, mad_shared_time now,
                      uint16_t rate) {
    const uint64_t current = mad_sample_at(now, rate);
    const uint64_t limit = samples_in(LOSS_LIMIT, rate);
    if (!input->has_next) {
        const uint64_t since = mad_sample_at(input->since, rate);
        input->has_next = true;
        input->next = since < current ? since : current;
    }
    if (input->next + limit >= current) {
        return;
    }
    const uint64_t frame_samples =
        input->frame_samples != 0
            ? input->frame_samples
            : (uint64_t)MAD_FRAME_SIZE_MAX * mad_rate_multiple(rate);
    if (frame_samples != 0) {
        count_lost(input, current - limit, frame_samples);
    }
}

/**
 * Sums up how an input has been doing.
 *
 * @param input The input, whose route has not been refused.
 * @param now The time of the audio clocks.
 * @return The highest status that applies.
 */
static mad_input_status status_of(const mad_audio_input *input,
                                  mad_shared_time now) {
    if (input->rejection != MAD_INPUT_NORMAL) {
        return input->rejection;
    }
    if (!input->has_arrived && now.ns - input->since.ns >= LOSS_LIMIT) {
        return MAD_INPUT_NO_FRAMES;
    }
    if (input->has_late) {
        return MAD_INPUT_FRAMES_LATE;
    }
    return input->has_lost ? MAD_INPUT_FRAMES_LOST : MAD_INPUT_NORMAL;
}

/**
 *
 */
void mad_audio_take_report(mad_audio *audio, mad_shared_time now,
                           mad_audio_report *report) {
    const mad_audio_plan *plan = &audio->plan;
    report->count = 0;
    for (size_t i = 0; i < audio->config.input_count; ++i) {
        const mad_audio_route *route = &plan->inputs[i];
        mad_audio_input *input = &audio->inputs[i];
        if (route->source.value == 0) {
            continue;
        }
        const bool is_active =
            !route->refused && !plan->is_changing && plan->rate != 0;
        if (is_active && route->is_expected) {
            find_lost(input, now, plan->rate);
        }
        uint8_t status = route->refused ? MAD_INPUT_REFUSED : MAD_INPUT_NORMAL;
        if (is_active) {
            status = status_of(input, now);
        }
        const uint64_t margin =
            input->margin == NO_MARGIN ? 0 : input->margin / US;
        const mad_input_report entry = {
            .input = (uint8_t)(i + 1),
            .status = status,
            .source = route->source,
            .late_count = input->late_count,
            .lost_count = input->lost_count,
            .margin_us = margin < UINT16_MAX ? (uint16_t)margin : UINT16_MAX};
        report->inputs[report->count++] = entry;
        observe(input, now);
    }
}
