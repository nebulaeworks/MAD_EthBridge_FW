#include "internal.h"

/**
 * Whether a peer has a controller.
 *
 * @param peer The peer.
 * @return Whether it has, as far as this bridge knows.
 */
static bool has_controller(const mad_peer *peer) {
    return mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
           peer->described && peer->message.sender.has_card &&
           (peer->message.card.caps & MAD_CAP_HID) != 0;
}

/**
 * Takes the interrupts that the bridge's own card has raised.
 *
 * @internal
 * They wait until the card is listed, because it has no handle before that.
 *
 * @param bridge The bridge.
 * @param event Where to put the interrupt, if there is one.
 * @return Whether there is one.
 */
static bool take_own_interrupt(mad_bridge *bridge, mad_card_event *event) {
    const mad_state_card *own =
        mad_state_find_card(&bridge->store.current, bridge->config.id);
    if (own == nullptr || !own->present ||
        own->card.id != bridge->card.identity.id) {
        return false;
    }
    const uint16_t flags =
        mad_card_take_interrupts(&bridge->card, (uint16_t)~MAD_INT_MAILBOX);
    if (flags == 0) {
        return false;
    }
    *event = (mad_card_event){.card = own->handle, .flags = flags};
    return true;
}

/**
 * Tells the peers that have a controller about an interrupt.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param event The interrupt.
 */
static void notify_peers(mad_bridge *bridge, mad_instant now,
                         const mad_card_event *event) {
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (has_controller(peer)) {
            mad_requests_notify(&bridge->requests, now, peer->id, event);
        }
    }
}

/**
 *
 */
void mad_interrupts_poll(mad_bridge *bridge, mad_instant now) {
    mad_card_event event;
    const bool has_interrupt = take_own_interrupt(bridge, &event);
    if (has_interrupt) {
        notify_peers(bridge, now, &event);
    }
    mad_controller_world world = mad_bridge_controller_world(bridge, now);
    world.interrupt = has_interrupt ? &event : nullptr;
    mad_controller_poll_events(&bridge->controller, &world);
}

/**
 * @internal
 * If there is no room, the message is forgotten, as if it had been lost. Its
 * sender then repeats it.
 */
void mad_interrupts_take_message(mad_bridge *bridge, mad_instant now,
                                 mad_bridge_id source,
                                 const mad_control_header *header,
                                 const uint8_t *body) {
    if (header->type == MAD_FRAME_REPLY) {
        mad_requests_take_reply(&bridge->requests, source, header, body);
        return;
    }
    mad_card_event event;
    if (!mad_read_event(body, header->length, &event)) {
        return;
    }
    uint8_t place;
    if (!mad_requests_take_request(&bridge->requests, now, source, header,
                                   &place)) {
        return;
    }
    if (mad_controller_is_active(&bridge->controller) && event.flags != 0 &&
        !mad_controller_add_interrupt(&bridge->controller, &event)) {
        mad_requests_forget(&bridge->requests, place);
        return;
    }
    const mad_command_reply reply = {.result = MAD_RESULT_SUCCESS};
    mad_requests_reply(&bridge->requests, place, &reply);
}
