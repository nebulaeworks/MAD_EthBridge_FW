#include "streams/report.h"

#include "wire/bytes.h"
#include "wire/frame.h"

/** Bytes in a REPORT message, before the entries. */
static constexpr size_t REPORT_SIZE = 4;

/** Bytes in each entry. */
static constexpr size_t ENTRY_SIZE = 10;

/**
 *
 */
bool mad_read_report(const uint8_t *body, size_t size,
                     mad_card_report *report) {
    if (size < REPORT_SIZE || body[2] > MAD_INPUTS_MAX ||
        size != REPORT_SIZE + body[2] * ENTRY_SIZE) {
        return false;
    }
    report->card.value = mad_get_u16(body);
    report->audio.count = body[2];
    for (size_t i = 0; i < report->audio.count; ++i) {
        const uint8_t *at = body + REPORT_SIZE + i * ENTRY_SIZE;
        const mad_input_report entry = {.input = at[0],
                                        .status = at[1],
                                        .source = {mad_get_u16(at + 2)},
                                        .late_count = mad_get_u16(at + 4),
                                        .lost_count = mad_get_u16(at + 6),
                                        .margin_us = mad_get_u16(at + 8)};
        if (entry.input == 0 || entry.input > MAD_INPUTS_MAX) {
            return false;
        }
        report->audio.inputs[i] = entry;
    }
    return true;
}

/**
 *
 */
size_t mad_write_report_frame(const mad_card_report *report, mad_bridge_id from,
                              uint8_t *bytes) {
    const size_t size = REPORT_SIZE + report->audio.count * ENTRY_SIZE;
    const mad_frame_header header = {.to = MAD_CONTROL_TO_ALL,
                                     .from = from,
                                     .type = MAD_FRAME_REQUEST,
                                     .message = MAD_MESSAGE_REPORT,
                                     .length = (uint16_t)size};
    uint8_t *body = mad_put_frame_header(bytes, &header);
    mad_put_u16(body, report->card.value);
    body[2] = report->audio.count;
    body[3] = 0;
    for (size_t i = 0; i < report->audio.count; ++i) {
        const mad_input_report *entry = &report->audio.inputs[i];
        uint8_t *at = body + REPORT_SIZE + i * ENTRY_SIZE;
        at[0] = entry->input;
        at[1] = entry->status;
        mad_put_u16(at + 2, entry->source.value);
        mad_put_u16(at + 4, entry->late_count);
        mad_put_u16(at + 6, entry->lost_count);
        mad_put_u16(at + 8, entry->margin_us);
    }
    return MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE + size;
}
