#include <string.h>

#include "contract/registers.h"
#include "controller/controller.h"

/** The registers that hold an event. */
static constexpr uint8_t EVENT_REGISTERS = 3;

/**
 * Has an event sent to the bridge's own controller.
 *
 * @param events What the controller knows.
 * @param type What has happened.
 * @param card The card that it is about, or the Host.
 * @param flags The details.
 */
static void tell(mad_events *events, mad_event_type type, mad_handle card,
                 uint16_t flags) {
    events->has_event = true;
    events->event.type = type;
    events->event.card = card;
    events->event.flags = flags;
}

/**
 * Finds the entry of a card that the controller knows, if it is still there
 * and has the same handle.
 *
 * @param state The state in effect.
 * @param told What the controller knows about the card.
 * @return The entry, or nullptr.
 */
static const mad_state_card *find_entry(const mad_state *state,
                                        const mad_told_card *told) {
    const mad_state_card *entry = mad_state_find_handle(state, told->handle);
    return entry != nullptr && entry->present && entry->card.id == told->id &&
                   mad_same_bridge(entry->bridge, told->bridge)
               ? entry
               : nullptr;
}

/**
 * Finds what the controller knows about a card, or notes that it is there.
 *
 * @param events What the controller knows.
 * @param entry The card, which is there.
 * @return What it knows.
 */
static mad_told_card *find_or_add(mad_events *events,
                                  const mad_state_card *entry) {
    for (uint16_t i = 0; i < events->told_count; ++i) {
        if (events->told[i].handle.value == entry->handle.value) {
            return &events->told[i];
        }
    }
    // Every other card in the table is in the state as well, so there is room.
    mad_told_card *told = &events->told[events->told_count++];
    const mad_told_card added = {.bridge = entry->bridge,
                                 .id = entry->card.id,
                                 .handle = entry->handle,
                                 .restarts = entry->restarts};
    *told = added;
    return told;
}

/**
 * Tells the controller about a card that is not there any more.
 *
 * @param events What the controller knows.
 * @param state The state in effect.
 * @return Whether there was one.
 */
static bool tell_removed(mad_events *events, const mad_state *state) {
    for (uint16_t i = 0; i < events->told_count; ++i) {
        if (find_entry(state, &events->told[i]) == nullptr) {
            tell(events, MAD_EVENT_CARD_REMOVED, events->told[i].handle, 0);
            events->told[i] = events->told[--events->told_count];
            return true;
        }
    }
    return false;
}

/**
 * Tells the controller about one thing that has happened to a card.
 *
 * @param events What the controller knows.
 * @param entry The card, which is there.
 * @return Whether there was anything.
 */
static bool tell_changed(mad_events *events, const mad_state_card *entry) {
    mad_told_card *told = find_or_add(events, entry);
    if (entry->ready &&
        (!told->is_added || told->restarts != entry->restarts)) {
        told->is_added = true;
        told->restarts = entry->restarts;
        tell(events, MAD_EVENT_CARD_ADDED, entry->handle, 0);
        return true;
    }
    const unsigned appeared = entry->faults & ~(unsigned)told->faults;
    if (appeared != 0) {
        uint16_t reason = 0;
        while ((appeared & (1U << reason)) == 0) {
            ++reason;
        }
        told->faults |= (uint16_t)(1U << reason);
        tell(events, MAD_EVENT_CARD_FAULT, entry->handle, reason);
        return true;
    }
    const bool is_over = told->faults != 0 && entry->faults == 0;
    told->faults = entry->faults;
    if (is_over) {
        tell(events, MAD_EVENT_CARD_FAULT, entry->handle, 0);
    }
    return is_over;
}

/**
 * Tells the controller about the first difference between what it knows and
 * the state in effect.
 *
 * @internal
 * Handles can move to other cards, so the controller first hears about all
 * those that are gone.
 *
 * @param events What the controller knows.
 * @param state The state in effect.
 * @return Whether there was one.
 */
static bool tell_difference(mad_events *events, const mad_state *state) {
    if (tell_removed(events, state)) {
        return true;
    }
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        // A coordinator that is not working properly could list a handle
        // twice. Going back and forth between the two would never end.
        if (entry->present &&
            mad_state_find_handle(state, entry->handle) == entry &&
            tell_changed(events, entry)) {
            return true;
        }
    }
    if (events->rate != state->rate) {
        events->rate = state->rate;
        tell(events, MAD_EVENT_RATE_CHANGED, (mad_handle){MAD_HOST_HANDLE},
             state->rate);
        return true;
    }
    return false;
}

/**
 * Compares what the controller knows with the state in effect, and tells it
 * about the first difference.
 *
 * @param events What the controller knows.
 * @param state The state in effect.
 * @param host_status What the Host's STATUS register reads.
 */
static void compare(mad_events *events, const mad_state *state,
                    uint16_t host_status) {
    if (!events->is_settled ||
        !mad_state_version_equal(events->settled, state->version)) {
        events->is_settled = false;
        if (tell_difference(events, state)) {
            return;
        }
        events->is_settled = true;
        events->settled = state->version;
    }
    if (events->host_status != host_status) {
        events->host_status = host_status;
        tell(events, MAD_EVENT_HOST_STATUS, (mad_handle){MAD_HOST_HANDLE},
             host_status);
    }
}

/**
 * Starts with a controller that has just become READY. It reads for itself
 * what is there.
 *
 * @param events What the controller knows.
 * @param state The state in effect.
 * @param host_status What the Host's STATUS register reads.
 */
static void begin(mad_events *events, const mad_state *state,
                  uint16_t host_status) {
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        if (entry->present) {
            mad_told_card *told = find_or_add(events, entry);
            told->is_added = entry->ready;
            told->faults = entry->faults;
        }
    }
    events->rate = state->rate;
    events->host_status = host_status;
}

/**
 * Tells the controller about the first interrupt that waits for it.
 *
 * @param events What the controller knows.
 */
static void tell_interrupt(mad_events *events) {
    if (events->interrupt_count == 0) {
        return;
    }
    tell(events, MAD_EVENT_CARD_INTERRUPT, events->interrupts[0].card,
         events->interrupts[0].flags);
    --events->interrupt_count;
    for (uint8_t i = 0; i < events->interrupt_count; ++i) {
        events->interrupts[i] = events->interrupts[i + 1];
    }
}

/**
 * Hands events to the bridge's own controller, one after another.
 *
 * @param events What the controller knows.
 * @param world What the bridge knows.
 */
static void hand_over(mad_events *events, const mad_controller_world *world) {
    mad_card *card = world->card;
    if (events->is_asked) {
        // It only fails if the card stops, and then all of this starts again.
        if (mad_card_take_transfer(card, MAD_USER_EVENTS) !=
            MAD_TRANSFER_DONE) {
            return;
        }
        events->is_asked = false;
        events->has_event = false;
    }
    if (!events->has_event) {
        compare(events, &world->store->current, world->host_status);
    }
    if (!events->has_event) {
        tell_interrupt(events);
    }
    if (events->has_event && card->transfer_stage == MAD_TRANSFER_NONE) {
        const mad_transfer transfer = {.user = MAD_USER_EVENTS,
                                       .is_write = true,
                                       .address = MAD_REG_EVENT_TYPE,
                                       .count = EVENT_REGISTERS,
                                       .values = {events->event.type,
                                                  events->event.card.value,
                                                  events->event.flags}};
        mad_card_ask(card, world->now, &transfer);
        events->is_asked = true;
    }
}

/**
 * Starts again if the controller has stopped, started or restarted since the
 * events were last handled.
 *
 * @param controller The controller.
 * @param world What the bridge knows.
 */
static void follow_restart(mad_controller *controller,
                           const mad_controller_world *world) {
    mad_events *events = &controller->events;
    if (events->is_active == controller->is_active &&
        events->restarts == controller->restarts) {
        return;
    }
    memset(events, 0, sizeof *events);
    (void)mad_card_take_transfer(world->card, MAD_USER_EVENTS);
    events->is_active = controller->is_active;
    events->restarts = controller->restarts;
    if (events->is_active) {
        begin(events, &world->store->current, world->host_status);
    }
}

/**
 *
 */
void mad_controller_poll_events(mad_controller *controller,
                                const mad_controller_world *world) {
    follow_restart(controller, world);
    mad_events *events = &controller->events;
    if (!events->is_active) {
        return;
    }
    if (world->interrupt != nullptr) {
        (void)mad_controller_add_interrupt(controller, world->interrupt);
    }
    hand_over(events, world);
}

/**
 *
 */
bool mad_controller_add_interrupt(mad_controller *controller,
                                  const mad_card_event *interrupt) {
    mad_events *events = &controller->events;
    for (uint8_t i = 0; i < events->interrupt_count; ++i) {
        if (events->interrupts[i].card.value == interrupt->card.value) {
            events->interrupts[i].flags |= interrupt->flags;
            return true;
        }
    }
    if (events->interrupt_count == MAD_INTERRUPTS_MAX) {
        return false;
    }
    events->interrupts[events->interrupt_count++] = *interrupt;
    return true;
}

/**
 *
 */
bool mad_controller_is_active(const mad_controller *controller) {
    return controller->is_active;
}
