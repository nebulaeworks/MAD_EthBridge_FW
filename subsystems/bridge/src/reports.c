#include "reports.h"

#include "base/time_units.h"
#include "internal.h"
#include "wire/bytes.h"
#include "wire/frame.h"

/** How often each bridge reports. */
static constexpr uint64_t REPORT_INTERVAL = 1 * MAD_SECOND;

/** How long every report has to be bad before that is a fault. */
static constexpr uint64_t FAULT_LIMIT = 5 * MAD_SECOND;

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

/**
 *
 */
void mad_reports_start(mad_bridge *bridge, mad_instant now) {
    bridge->reports.due = mad_instant_after(
        now, mad_random_below(&bridge->random, REPORT_INTERVAL));
}

/**
 *
 */
void mad_reports_forget(mad_bridge *bridge) {
    bridge->reports.count = 0;
    bridge->reports.is_waiting = false;
}

/**
 * Finds what is known about an input.
 *
 * @param reports What is known about all of them.
 * @param card The card that receives.
 * @param input Its input.
 * @return The entry, or nullptr if there is none.
 */
static mad_known_input *find(mad_reports *reports, mad_handle card,
                             uint8_t input) {
    for (uint16_t i = 0; i < reports->count; ++i) {
        mad_known_input *known = &reports->inputs[i];
        if (known->card.value == card.value && known->last.input == input) {
            return known;
        }
    }
    return nullptr;
}

/**
 * Forgets the inputs that the state has no route for any more.
 *
 * @param reports What is known about all of them.
 * @param state The state.
 */
static void drop_unused(mad_reports *reports, const mad_state *state) {
    uint16_t kept = 0;
    for (uint16_t i = 0; i < reports->count; ++i) {
        const mad_known_input known = reports->inputs[i];
        if (mad_state_find_route(state, known.card, known.last.input) !=
            nullptr) {
            reports->inputs[kept++] = known;
        }
    }
    reports->count = kept;
}

/**
 * Finds what is known about an input, or makes room for it.
 *
 * @param reports What is known about all of them.
 * @param state The state, which has a route for the input.
 * @param card The card that receives.
 * @param input Its input.
 * @return The entry.
 */
static mad_known_input *find_or_add(mad_reports *reports,
                                    const mad_state *state, mad_handle card,
                                    uint8_t input) {
    mad_known_input *known = find(reports, card, input);
    if (known != nullptr) {
        return known;
    }
    if (reports->count == MAD_ROUTES_MAX) {
        // This always makes room: each entry that is kept has a route of its
        // own, and so does the new one.
        drop_unused(reports, state);
    }
    known = &reports->inputs[reports->count++];
    // Without a source, whatever is reported first counts as a change.
    *known = (mad_known_input){.card = card, .last = {.input = input}};
    return known;
}

/**
 * Whether a card is there and enabled.
 *
 * @param bridge The bridge.
 * @param card The card, or nullptr.
 * @return Whether it is, as far as this bridge knows.
 */
static bool is_in_use(const mad_bridge *bridge, const mad_state_card *card) {
    if (card == nullptr || !card->present) {
        return false;
    }
    const mad_card_settings *settings =
        mad_bridge_find_settings(bridge, card->bridge, card->card.id);
    return settings != nullptr && settings->enable != 0;
}

/**
 * Whether an input should still be receiving the stream that the last report
 * was about.
 *
 * @param bridge The bridge.
 * @param state The state.
 * @param known The input.
 * @return Whether it should.
 */
static bool should_receive(const mad_bridge *bridge, const mad_state *state,
                           const mad_known_input *known) {
    const mad_state_route *route =
        mad_state_find_route(state, known->card, known->last.input);
    return route != nullptr &&
           route->source.value == known->last.source.value &&
           is_in_use(bridge, mad_state_find_handle(state, known->card)) &&
           mad_reports_is_expected(bridge, state, route);
}

/**
 * Forgets that anything was wrong with an input.
 *
 * @param known The input.
 */
static void clear(mad_known_input *known) {
    known->is_failing = false;
    known->bad_since.ns = MAD_NEVER;
}

/**
 * Remembers a report.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param report The report, from the bridge that has the card.
 */
static void take(mad_bridge *bridge, mad_instant now,
                 const mad_card_report *report) {
    const mad_state *state = mad_store_held(&bridge->store);
    for (size_t i = 0; i < report->audio.count; ++i) {
        const mad_input_report *entry = &report->audio.inputs[i];
        if (mad_state_find_route(state, report->card, entry->input) ==
            nullptr) {
            continue;
        }
        mad_known_input *known =
            find_or_add(&bridge->reports, state, report->card, entry->input);
        if (known->last.source.value != entry->source.value) {
            clear(known);
        }
        known->last = *entry;
        if (entry->status == MAD_INPUT_NORMAL ||
            !should_receive(bridge, state, known)) {
            clear(known);
            continue;
        }
        if (known->bad_since.ns == MAD_NEVER) {
            known->bad_since = now;
        }
        known->is_failing |= mad_instant_reached(
            mad_instant_after(known->bad_since, FAULT_LIMIT), now);
    }
}

/**
 *
 */
void mad_reports_take_message(mad_bridge *bridge, mad_instant now,
                              mad_bridge_id source,
                              const mad_control_header *header,
                              const uint8_t *body) {
    mad_card_report report;
    if (header->type != MAD_FRAME_REQUEST ||
        !mad_read_report(body, header->length, &report)) {
        return;
    }
    // Another system may use the same handle for a different card.
    const mad_state_card *card =
        mad_state_find_handle(mad_store_held(&bridge->store), report.card);
    if (card != nullptr && mad_same_bridge(card->bridge, source)) {
        take(bridge, now, &report);
    }
}

/**
 *
 */
void mad_reports_take_own(mad_bridge *bridge, mad_instant now,
                          const mad_audio_report *report) {
    const mad_state_card *own =
        mad_own_entry(bridge, mad_store_held(&bridge->store));
    if (own == nullptr || report->count == 0) {
        return;
    }
    bridge->reports.own.card = own->handle;
    bridge->reports.own.audio = *report;
    bridge->reports.is_waiting = true;
    take(bridge, now, &bridge->reports.own);
}

/**
 *
 */
bool mad_reports_poll(mad_bridge *bridge, mad_instant now, mad_action *action) {
    mad_reports *reports = &bridge->reports;
    if (!mad_instant_reached(reports->due, now)) {
        return false;
    }
    while (mad_instant_reached(reports->due, now)) {
        reports->due = mad_instant_after(reports->due, REPORT_INTERVAL);
    }
    action->kind = MAD_ACTION_AUDIO_REPORT;
    return true;
}

/**
 *
 */
bool mad_reports_send(mad_bridge *bridge, mad_action *action) {
    if (!bridge->reports.is_waiting) {
        return false;
    }
    bridge->reports.is_waiting = false;
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size = mad_write_report_frame(
        &bridge->reports.own, bridge->config.id, action->frame);
    return true;
}

/**
 *
 */
const mad_input_report *mad_reports_find(const mad_bridge *bridge,
                                         const mad_state_route *route) {
    const mad_reports *reports = &bridge->reports;
    for (uint16_t i = 0; i < reports->count; ++i) {
        const mad_known_input *known = &reports->inputs[i];
        if (known->card.value == route->dest.value &&
            known->last.input == route->input) {
            return known->last.source.value == route->source.value
                       ? &known->last
                       : nullptr;
        }
    }
    return nullptr;
}

/**
 *
 */
bool mad_reports_is_expected(const mad_bridge *bridge, const mad_state *state,
                             const mad_state_route *route) {
    return is_in_use(bridge, mad_state_find_handle(state, route->source));
}

/**
 * @internal
 * What was reported while nothing had to arrive does not count towards the time
 * limit later on.
 */
bool mad_reports_has_fault(mad_bridge *bridge, const mad_state *state,
                           const mad_state_card *card) {
    mad_reports *reports = &bridge->reports;
    bool has_fault = false;
    for (uint16_t i = 0; i < reports->count; ++i) {
        mad_known_input *known = &reports->inputs[i];
        if (known->card.value != card->handle.value ||
            known->bad_since.ns == MAD_NEVER) {
            continue;
        }
        if (!should_receive(bridge, state, known)) {
            clear(known);
        }
        has_fault |= known->is_failing;
    }
    return has_fault;
}
