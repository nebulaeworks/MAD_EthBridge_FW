#include "audio/audio_frame.h"

#include "wire/bytes.h"
#include "wire/frame.h"

/** The MAC address of a stream is this, plus the source's handle. */
static constexpr mad_bridge_id STREAM_ADDRESS = {
    {0x03, 0x4D, 0x41, 0x44, 0x00, 0x00}};

/**
 *
 */
bool mad_read_audio_header(const uint8_t *payload, size_t size,
                           mad_audio_header *header) {
    if (size < MAD_AUDIO_HEADER_SIZE || payload[0] != MAD_PROTOCOL_VERSION ||
        payload[1] != MAD_FRAME_AUDIO) {
        return false;
    }
    header->rate = mad_get_u16(payload + 2);
    header->format = payload[4];
    header->samples = payload[5];
    header->source.value = mad_get_u16(payload + 6);
    header->first_sample = mad_get_u64(payload + 8);
    return true;
}

/**
 *
 */
mad_stereo mad_read_stereo(const uint8_t *payload, size_t index) {
    const uint8_t *at =
        payload + MAD_AUDIO_HEADER_SIZE + index * MAD_STEREO_SIZE;
    const mad_stereo sample = {(int32_t)mad_get_u32(at),
                               (int32_t)mad_get_u32(at + 4)};
    return sample;
}

/**
 *
 */
size_t mad_write_audio_header(const mad_audio_header *header,
                              mad_bridge_id from, uint8_t *bytes) {
    mad_put_id(bytes, STREAM_ADDRESS);
    mad_put_u16(bytes + 4, header->source.value);
    mad_put_id(bytes + 6, from);
    mad_put_u16(bytes + 12, MAD_ETHERTYPE);

    uint8_t *payload = bytes + MAD_ETHERNET_HEADER_SIZE;
    payload[0] = MAD_PROTOCOL_VERSION;
    payload[1] = MAD_FRAME_AUDIO;
    mad_put_u16(payload + 2, header->rate);
    payload[4] = header->format;
    payload[5] = header->samples;
    mad_put_u16(payload + 6, header->source.value);
    mad_put_u64(payload + 8, header->first_sample);
    return MAD_ETHERNET_HEADER_SIZE + MAD_AUDIO_HEADER_SIZE +
           header->samples * MAD_STEREO_SIZE;
}

/**
 *
 */
void mad_write_stereo(uint8_t *bytes, size_t index, mad_stereo sample) {
    uint8_t *at = bytes + MAD_ETHERNET_HEADER_SIZE + MAD_AUDIO_HEADER_SIZE +
                  index * MAD_STEREO_SIZE;
    mad_put_u32(at, (uint32_t)sample.left);
    mad_put_u32(at + 4, (uint32_t)sample.right);
}
