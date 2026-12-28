/**
 * @file
 * The audio streams of a system: what the bridge has to send and receive, and
 * how every input of every card is doing, as the REPORT messages tell.
 *
 * It only works on its own struct. What it needs to know of the bridge is
 * passed in, and what it finds out is returned.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "audio/audio.h"
#include "base/time_units.h"
#include "base/types.h"
#include "remembered_settings/remembered_settings.h"
#include "state/state.h"
#include "state/store.h"
#include "streams/report.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** How often each bridge reports. The first report comes a random part of this
 * time after the bridge starts. */
constexpr uint64_t MAD_REPORT_INTERVAL = 1 * MAD_SECOND;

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
 * What a bridge knows about all streams.
 */
typedef struct mad_streams {
    /** What the bridge's audio has been told to do. */
    mad_audio_plan plan;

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
} mad_streams;

/**
 * What the streams depend on in the bridge, which the bridge puts together when
 * it asks.
 */
typedef struct mad_streams_world {
    /** The state in effect, the draft, and the one that waits. */
    const mad_store *store;

    /** What is remembered about cards. */
    const mad_remembered_settings *remembered_settings;

    /** What the remembered settings have to know about the bridge, which
     * includes the bridge's own ID and its card. */
    mad_remembered_settings_world remembered_settings_world;

    /** The current time. */
    mad_instant now;
} mad_streams_world;

/**
 * Starts with nothing known.
 *
 * @param streams The streams.
 * @param first When to send the first report. The bridge picks a random time
 * within MAD_REPORT_INTERVAL.
 */
void mad_streams_start(mad_streams *streams, mad_instant first);

/**
 * Forgets what the reports said, and the one that was to be sent.
 *
 * @param streams The streams.
 */
void mad_streams_forget(mad_streams *streams);

/**
 * Notes that the link has gone up or down. A report that has not been sent by
 * then is out of date.
 *
 * @param streams The streams.
 */
void mad_streams_change_link(mad_streams *streams);

/**
 * Works out whether the bridge's audio has to do something different.
 *
 * @param streams The streams.
 * @param world What they depend on.
 * @param plan Where to put the plan, if it has changed.
 * @return Whether it has.
 */
[[nodiscard]] bool mad_streams_new_plan(mad_streams *streams,
                                        const mad_streams_world *world,
                                        mad_audio_plan *plan);

/**
 * Finds whether the bridge's audio has to report on its own card.
 *
 * @param streams The streams.
 * @param now The current time.
 * @return Whether it is time. Each time that it is, the next one is planned.
 */
[[nodiscard]] bool mad_streams_report_is_due(mad_streams *streams,
                                             mad_instant now);

/**
 * Takes what the bridge's audio has to report about its own card.
 *
 * @param streams The streams.
 * @param world What they depend on.
 * @param report The report.
 */
void mad_streams_take_own(mad_streams *streams, const mad_streams_world *world,
                          const mad_audio_report *report);

/**
 * Takes a REPORT message from another bridge.
 *
 * @param streams The streams.
 * @param world What they depend on.
 * @param source The bridge that sent it.
 * @param header The control header.
 * @param body What follows the control header.
 */
void mad_streams_take_message(mad_streams *streams,
                              const mad_streams_world *world,
                              mad_bridge_id source,
                              const mad_control_header *header,
                              const uint8_t *body);

/**
 * Writes the REPORT message about the bridge's own card, if there is one that
 * has not been sent.
 *
 * @param streams The streams.
 * @param from The bridge's own ID.
 * @param frame Where to put it.
 * @return Whether there was one.
 */
[[nodiscard]] bool mad_streams_send(mad_streams *streams, mad_bridge_id from,
                                    mad_frame *frame);

/**
 * Finds the last report about the input that a route leads to.
 *
 * @param streams The streams.
 * @param route The route.
 * @return The report, or nullptr if there is none for this source.
 */
[[nodiscard]] const mad_input_report *
mad_streams_find(const mad_streams *streams, const mad_state_route *route);

/**
 * Whether a card has an input that has not received its stream for so long
 * that this is a fault.
 *
 * @param streams The streams.
 * @param world What they depend on.
 * @param state The state that lists the card.
 * @param card The card.
 * @return Whether it has.
 */
[[nodiscard]] bool mad_streams_has_fault(mad_streams *streams,
                                         const mad_streams_world *world,
                                         const mad_state *state,
                                         const mad_state_card *card);

/**
 * Finds when the streams have to be looked at next.
 *
 * @param streams The streams.
 * @return When the next report is due.
 */
[[nodiscard]] mad_instant mad_streams_next_poll(const mad_streams *streams);

#ifdef __cplusplus
}
#endif
