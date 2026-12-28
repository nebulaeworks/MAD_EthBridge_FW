/**
 * @file
 * The REPORT message, which tells every bridge how the inputs of a card are
 * doing.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "audio/audio.h"
#include "base/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A REPORT message.
 */
typedef struct mad_card_report {
    /** The card that receives. */
    mad_handle card;

    /** How its inputs have been doing. */
    mad_audio_report audio;
} mad_card_report;

/**
 * Reads a whole REPORT message.
 *
 * @param body What follows the control header.
 * @param size The LENGTH from the control header.
 * @param report Where to put the result.
 * @return Whether size is right for it, and it is about inputs that exist.
 */
[[nodiscard]] bool mad_read_report(const uint8_t *body, size_t size,
                                   mad_card_report *report);

/**
 * Writes a whole Ethernet frame that sends a REPORT to every bridge.
 *
 * @param report The report.
 * @param from The bridge that sends it.
 * @param bytes Where to write it. Needs MAD_CONTROL_FRAME_MAX bytes.
 * @return How many bytes were written.
 */
size_t mad_write_report_frame(const mad_card_report *report, mad_bridge_id from,
                              uint8_t *bytes);

#ifdef __cplusplus
}
#endif
