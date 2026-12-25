/**
 * @file
 * The frames that carry audio: section 5 of the MAD Ethernet transport
 * specification. Everything on the wire is big-endian.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The only FORMAT so far, which is 32-bit stereo. */
constexpr uint8_t MAD_AUDIO_FORMAT = 1;

/** Bytes in an audio frame between the Ethernet header and the samples. */
constexpr size_t MAD_AUDIO_HEADER_SIZE = 16;

/** Bytes in one stereo sample. */
constexpr size_t MAD_STEREO_SIZE = 8;

/** The largest frame size, in base samples. */
constexpr uint8_t MAD_FRAME_SIZE_MAX = 6;

/** The most stereo samples in a frame: 6 base samples of 8 each. */
constexpr size_t MAD_AUDIO_SAMPLES_MAX = 48;

/** Bytes in the longest audio frame, without its checksum. */
constexpr size_t MAD_AUDIO_FRAME_MAX = MAD_ETHERNET_HEADER_SIZE +
                                       MAD_AUDIO_HEADER_SIZE +
                                       MAD_AUDIO_SAMPLES_MAX * MAD_STEREO_SIZE;

/**
 * One stereo sample.
 */
typedef struct mad_stereo {
    /** The left channel. */
    int32_t left;

    /** The right channel. */
    int32_t right;
} mad_stereo;

/**
 * What an audio frame says about its samples.
 */
typedef struct mad_audio_header {
    /** The sample rate, in units of 100 Hz. */
    uint16_t rate;

    /** How the samples are stored. */
    uint8_t format;

    /** How many stereo samples there are. */
    uint8_t samples;

    /** The card that they come from. */
    mad_handle source;

    /** The number of the first one. */
    uint64_t first_sample;
} mad_audio_header;

/**
 * Reads the header of an audio frame.
 *
 * @param payload The payload of an Ethernet frame.
 * @param size How many bytes it has.
 * @param header Where to put the result.
 * @return Whether it is an audio frame of this library's own version. Its
 * FORMAT may still be unknown, and its samples may be cut short.
 */
[[nodiscard]] bool mad_read_audio_header(const uint8_t *payload, size_t size,
                                         mad_audio_header *header);

/**
 * Reads one sample of an audio frame.
 *
 * @param payload The payload of the Ethernet frame, which must hold it.
 * @param index Which sample, from 0.
 * @return The sample.
 */
[[nodiscard]] mad_stereo mad_read_stereo(const uint8_t *payload, size_t index);

/**
 * Writes the Ethernet header and the audio header of a frame.
 *
 * @param header What it says.
 * @param from The bridge that sends it.
 * @param bytes Where to write them. A whole frame needs up to
 * MAD_AUDIO_FRAME_MAX bytes.
 * @return How many bytes the frame has, with its samples.
 */
size_t mad_write_audio_header(const mad_audio_header *header,
                              mad_bridge_id from, uint8_t *bytes);

/**
 * Writes one sample of an audio frame.
 *
 * @param bytes Where the frame starts.
 * @param index Which sample, from 0 and below MAD_AUDIO_SAMPLES_MAX.
 * @param sample The sample.
 */
void mad_write_stereo(uint8_t *bytes, size_t index, mad_stereo sample);

#ifdef __cplusplus
}
#endif
