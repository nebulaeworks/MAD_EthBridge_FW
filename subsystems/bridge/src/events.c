#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "internal.h"

/** How long to wait for a reply before sending an EVENT message again. */
static constexpr uint64_t REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send one in all: once, then three times more. */
static constexpr uint8_t TRIES = 4;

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
 * Compares what the controller knows with the state in effect, and tells it
 * about the first difference.
 *
 * @internal
 * Handles can move to other cards, so the controller first hears about all
 * those that are gone.
 *
 * @param bridge The bridge.
 */
static void compare(mad_bridge *bridge) {
    mad_events *events = &bridge->events;
    const mad_state *state = &bridge->store.current;
    const mad_handle host = {MAD_HOST_HANDLE};
    if (!events->is_settled ||
        !mad_state_version_equal(events->settled, state->version)) {
        events->is_settled = false;
        if (tell_removed(events, state)) {
            return;
        }
        for (size_t i = 0; i < state->card_count; ++i) {
            const mad_state_card *entry = &state->cards[i];
            // A coordinator that is not working properly could list a handle
            // twice. Going back and forth between the two would never end.
            if (entry->present &&
                mad_state_find_handle(state, entry->handle) == entry &&
                tell_changed(events, entry)) {
                return;
            }
        }
        if (events->rate != state->rate) {
            events->rate = state->rate;
            tell(events, MAD_EVENT_RATE_CHANGED, host, state->rate);
            return;
        }
        events->is_settled = true;
        events->settled = state->version;
    }
    const uint16_t status = mad_bridge_host_status(bridge);
    if (events->host_status != status) {
        events->host_status = status;
        tell(events, MAD_EVENT_HOST_STATUS, host, status);
    }
}

/**
 * Starts with a controller that has just become READY. It reads for itself
 * what is there.
 *
 * @param bridge The bridge.
 */
static void begin(mad_bridge *bridge) {
    mad_events *events = &bridge->events;
    const mad_state *state = &bridge->store.current;
    for (size_t i = 0; i < state->card_count; ++i) {
        const mad_state_card *entry = &state->cards[i];
        if (entry->present) {
            mad_told_card *told = find_or_add(events, entry);
            told->is_added = entry->ready;
            told->faults = entry->faults;
        }
    }
    events->rate = state->rate;
    events->host_status = mad_bridge_host_status(bridge);
}

/**
 * Adds an interrupt to those that wait for the bridge's own controller.
 *
 * @param events What the controller knows.
 * @param interrupt The interrupt.
 * @return Whether there was room.
 */
static bool add_interrupt(mad_events *events, const mad_card_event *interrupt) {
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
 * @param bridge The bridge, whose controller runs.
 * @param now The current time.
 */
static void hand_over(mad_bridge *bridge, mad_instant now) {
    mad_events *events = &bridge->events;
    mad_card *card = &bridge->card;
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
        compare(bridge);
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
        mad_card_ask(card, now, &transfer);
        events->is_asked = true;
    }
}

/**
 * Whether a peer has a controller.
 *
 * @param peer The peer.
 * @return Whether it has, as far as this bridge knows.
 */
static bool has_controller(const mad_peer *peer) {
    return mad_peer_counts(peer) && peer->described &&
           peer->message.sender.has_card &&
           (peer->message.card.caps & MAD_CAP_HID) != 0;
}

/**
 * Passes on the interrupts that the bridge's own card has raised.
 *
 * @internal
 * They wait until the card is listed, because it has no handle before that.
 *
 * @param bridge The bridge.
 */
static void pass_on_interrupts(mad_bridge *bridge) {
    const mad_state_card *own =
        mad_state_find_card(&bridge->store.current, bridge->config.id);
    if (own == nullptr || !own->present ||
        own->card.id != bridge->card.identity.id) {
        return;
    }
    const uint16_t flags =
        mad_card_take_interrupts(&bridge->card, (uint16_t)~MAD_INT_MAILBOX);
    if (flags == 0) {
        return;
    }
    const mad_card_event event = {.card = own->handle, .flags = flags};
    if (bridge->events.is_active) {
        (void)add_interrupt(&bridge->events, &event);
    }
    for (size_t i = 0; bridge->link_up && i < bridge->peers.count; ++i) {
        mad_card_event *waiting = &bridge->peers.list[i].delivery.waiting;
        if (has_controller(&bridge->peers.list[i])) {
            const bool is_same = waiting->card.value == event.card.value;
            waiting->flags = (uint16_t)(flags | (is_same ? waiting->flags : 0));
            waiting->card = event.card;
        }
    }
}

/**
 * Goes on with the EVENT messages to another bridge.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param peer The other one.
 */
static void deliver(mad_bridge *bridge, mad_instant now, mad_peer *peer) {
    mad_event_delivery *delivery = &peer->delivery;
    if (delivery->is_active && delivery->sent == TRIES &&
        mad_instant_reached(delivery->due, now)) {
        delivery->is_active = false;
    }
    if (!delivery->is_active && delivery->waiting.flags != 0) {
        delivery->is_active = true;
        delivery->event = delivery->waiting;
        delivery->waiting.flags = 0;
        delivery->id = mad_commands_next_id(&bridge->commands);
        delivery->sent = 0;
        delivery->due = now;
    }
}

/**
 *
 */
void mad_events_poll(mad_bridge *bridge, mad_instant now) {
    mad_events *events = &bridge->events;
    const mad_controller *controller = &bridge->controller;
    if (events->is_active != controller->is_active ||
        events->restarts != controller->restarts) {
        memset(events, 0, sizeof *events);
        (void)mad_card_take_transfer(&bridge->card, MAD_USER_EVENTS);
        events->is_active = controller->is_active;
        events->restarts = controller->restarts;
        if (events->is_active) {
            begin(bridge);
        }
    }
    pass_on_interrupts(bridge);
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        deliver(bridge, now, &bridge->peers.list[i]);
    }
    if (events->is_active) {
        hand_over(bridge, now);
    }
}

/**
 *
 */
bool mad_events_send(mad_bridge *bridge, mad_instant now, mad_action *action) {
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        mad_peer *peer = &bridge->peers.list[i];
        mad_event_delivery *delivery = &peer->delivery;
        if (delivery->is_active && mad_instant_reached(delivery->due, now)) {
            ++delivery->sent;
            delivery->due = mad_instant_after(now, REPLY_TIMEOUT);
            action->kind = MAD_ACTION_SEND_FRAME;
            action->frame_size =
                mad_write_event_frame(&delivery->event, bridge->config.id,
                                      peer->id, delivery->id, action->frame);
            return true;
        }
    }
    return false;
}

/**
 *
 */
mad_instant mad_events_next_poll(const mad_bridge *bridge) {
    mad_instant next = {MAD_NEVER};
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_event_delivery *delivery = &bridge->peers.list[i].delivery;
        if (delivery->is_active) {
            next = mad_instant_earlier(next, delivery->due);
        }
    }
    return next;
}

/**
 *
 */
void mad_events_lose_link(mad_bridge *bridge) {
    const mad_event_delivery none = {};
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        bridge->peers.list[i].delivery = none;
    }
}

/**
 * @internal
 * If there is no room, the message is forgotten, as if it had been lost. Its
 * sender then repeats it.
 */
void mad_events_take_message(mad_bridge *bridge, mad_instant now,
                             mad_bridge_id source,
                             const mad_control_header *header,
                             const uint8_t *body) {
    if (header->type == MAD_FRAME_REPLY) {
        mad_peer *peer = mad_peers_find(&bridge->peers, source);
        if (peer != nullptr && peer->delivery.sent > 0 &&
            header->request_id == peer->delivery.id) {
            peer->delivery.is_active = false;
        }
        return;
    }
    mad_card_event event;
    if (!mad_read_event(body, header->length, &event)) {
        return;
    }
    uint8_t place;
    if (!mad_commands_take_request(&bridge->commands, now, source, header,
                                   &place)) {
        return;
    }
    if (bridge->events.is_active && event.flags != 0 &&
        !add_interrupt(&bridge->events, &event)) {
        mad_commands_forget(&bridge->commands, place);
        return;
    }
    const mad_command_reply reply = {.result = MAD_RESULT_SUCCESS};
    mad_commands_reply(&bridge->commands, place, &reply);
}
