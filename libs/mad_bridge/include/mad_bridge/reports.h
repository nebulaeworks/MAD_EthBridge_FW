/**
 * @file
 * How the inputs of every card are doing: the REPORT messages that bridges
 * send, and what each of them remembers about those of the others.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/audio.h"
#include "mad_bridge/state.h"
#include "mad_bridge/types.h"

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

/**
 * What a bridge knows about one input, which may be on another bridge.
 */
typedef struct mad_known_input {
    /** The card that receives. */
    mad_handle card;

    /** The last report about it. */
    mad_input_report last;

    /** Whether every report for a while has said that something is wrong. */
    bool is_failing;

    /** When the first of those came, or MAD_NEVER if the last one was good. */
    mad_instant bad_since;
} mad_known_input;

/**
 * What a bridge knows about all inputs.
 */
typedef struct mad_reports {
    /** When to report next about the bridge's own card. */
    mad_instant due;

    /** Whether its last report is still to be sent. */
    bool is_waiting;

    /** That report. */
    mad_card_report own;

    /** Entries in use in inputs. */
    uint16_t count;

    /** The inputs that have been reported. */
    mad_known_input inputs[MAD_ROUTES_MAX];
} mad_reports;

#ifdef __cplusplus
}
#endif
