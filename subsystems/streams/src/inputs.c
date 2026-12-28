#include "streams/streams.h"

#include "base/time_units.h"
#include "expected.h"
#include "wire/frame.h"

/** How long every report has to be bad before that is a fault. */
static constexpr uint64_t FAULT_LIMIT = 5 * MAD_SECOND;

/**
 * Finds what is known about an input.
 *
 * @param streams What is known about all of them.
 * @param card The card that receives.
 * @param input Its input.
 * @return The entry, or nullptr if there is none.
 */
static mad_known_input *find(mad_streams *streams, mad_handle card,
                             uint8_t input) {
    for (uint16_t i = 0; i < streams->count; ++i) {
        mad_known_input *known = &streams->inputs[i];
        if (known->card.value == card.value && known->last.input == input) {
            return known;
        }
    }
    return nullptr;
}

/**
 * Forgets the inputs that the state has no route for any more.
 *
 * @param streams What is known about all of them.
 * @param state The state.
 */
static void drop_unused(mad_streams *streams, const mad_state *state) {
    uint16_t kept = 0;
    for (uint16_t i = 0; i < streams->count; ++i) {
        const mad_known_input known = streams->inputs[i];
        if (mad_state_find_route(state, known.card, known.last.input) !=
            nullptr) {
            streams->inputs[kept++] = known;
        }
    }
    streams->count = kept;
}

/**
 * Finds what is known about an input, or makes room for it.
 *
 * @param streams What is known about all of them.
 * @param state The state, which has a route for the input.
 * @param card The card that receives.
 * @param input Its input.
 * @return The entry.
 */
static mad_known_input *find_or_add(mad_streams *streams,
                                    const mad_state *state, mad_handle card,
                                    uint8_t input) {
    mad_known_input *known = find(streams, card, input);
    if (known != nullptr) {
        return known;
    }
    if (streams->count == MAD_ROUTES_MAX) {
        // This always makes room: each entry that is kept has a route of its
        // own, and so does the new one.
        drop_unused(streams, state);
    }
    known = &streams->inputs[streams->count++];
    // Without a source, whatever is reported first counts as a change.
    *known = (mad_known_input){.card = card, .last = {.input = input}};
    return known;
}

/**
 * Whether a card is there and enabled.
 *
 * @param world What the streams depend on.
 * @param card The card, or nullptr.
 * @return Whether it is, as far as this bridge knows.
 */
static bool is_in_use(const mad_streams_world *world,
                      const mad_state_card *card) {
    if (card == nullptr || !card->present) {
        return false;
    }
    const mad_card_settings *settings = mad_remembered_settings_find(
        world->remembered_settings, &world->remembered_settings_world,
        card->bridge, card->card.id);
    return settings != nullptr && settings->enable != 0;
}

/**
 * Whether an input should still be receiving the stream that the last report
 * was about.
 *
 * @param world What the streams depend on.
 * @param state The state.
 * @param known The input.
 * @return Whether it should.
 */
static bool should_receive(const mad_streams_world *world,
                           const mad_state *state,
                           const mad_known_input *known) {
    const mad_state_route *route =
        mad_state_find_route(state, known->card, known->last.input);
    return route != nullptr &&
           route->source.value == known->last.source.value &&
           is_in_use(world, mad_state_find_handle(state, known->card)) &&
           mad_streams_is_expected(world, state, route);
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
 * @param streams What is known about all inputs.
 * @param world What they depend on.
 * @param report The report, from the bridge that has the card.
 */
static void take(mad_streams *streams, const mad_streams_world *world,
                 const mad_card_report *report) {
    const mad_state *state = mad_store_held(world->store);
    for (size_t i = 0; i < report->audio.count; ++i) {
        const mad_input_report *entry = &report->audio.inputs[i];
        if (mad_state_find_route(state, report->card, entry->input) ==
            nullptr) {
            continue;
        }
        mad_known_input *known =
            find_or_add(streams, state, report->card, entry->input);
        if (known->last.source.value != entry->source.value) {
            clear(known);
        }
        known->last = *entry;
        if (entry->status == MAD_INPUT_NORMAL ||
            !should_receive(world, state, known)) {
            clear(known);
            continue;
        }
        if (known->bad_since.ns == MAD_NEVER) {
            known->bad_since = world->now;
        }
        known->is_failing |= mad_instant_reached(
            mad_instant_after(known->bad_since, FAULT_LIMIT), world->now);
    }
}

/**
 *
 */
void mad_streams_take_message(mad_streams *streams,
                              const mad_streams_world *world,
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
        mad_state_find_handle(mad_store_held(world->store), report.card);
    if (card != nullptr && mad_same_bridge(card->bridge, source)) {
        take(streams, world, &report);
    }
}

/**
 *
 */
void mad_streams_take_own(mad_streams *streams, const mad_streams_world *world,
                          const mad_audio_report *report) {
    const mad_state_card *own = mad_remembered_settings_own_entry(
        &world->remembered_settings_world, mad_store_held(world->store));
    if (own == nullptr || report->count == 0) {
        return;
    }
    streams->own.card = own->handle;
    streams->own.audio = *report;
    streams->is_waiting = true;
    take(streams, world, &streams->own);
}

/**
 *
 */
bool mad_streams_send(mad_streams *streams, mad_bridge_id from,
                      mad_frame *frame) {
    if (!streams->is_waiting) {
        return false;
    }
    streams->is_waiting = false;
    frame->size = mad_write_report_frame(&streams->own, from, frame->bytes);
    return true;
}

/**
 *
 */
const mad_input_report *mad_streams_find(const mad_streams *streams,
                                         const mad_state_route *route) {
    for (uint16_t i = 0; i < streams->count; ++i) {
        const mad_known_input *known = &streams->inputs[i];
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
bool mad_streams_is_expected(const mad_streams_world *world,
                             const mad_state *state,
                             const mad_state_route *route) {
    return is_in_use(world, mad_state_find_handle(state, route->source));
}

/**
 * @internal
 * What was reported while nothing had to arrive does not count towards the time
 * limit later on.
 */
bool mad_streams_has_fault(mad_streams *streams, const mad_streams_world *world,
                           const mad_state *state, const mad_state_card *card) {
    bool has_fault = false;
    for (uint16_t i = 0; i < streams->count; ++i) {
        mad_known_input *known = &streams->inputs[i];
        if (known->card.value != card->handle.value ||
            known->bad_since.ns == MAD_NEVER) {
            continue;
        }
        if (!should_receive(world, state, known)) {
            clear(known);
        }
        has_fault |= known->is_failing;
    }
    return has_fault;
}
