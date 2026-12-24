#include "mad_bridge/bridge.h"

#include <string.h>

#include "mad_bridge/registers.h"
#include "time_units.h"

/** How often each bridge sends a BRIDGE message. */
#define REGULAR_INTERVAL (1 * MAD_SECOND)

/** Messages caused by the same event are spread over this long. */
#define EVENT_SPREAD (10 * MAD_MS)

/** A bridge not heard for this long is treated as removed. */
#define PEER_TIMEOUT (3 * MAD_SECOND)

/**
 * Builds this bridge's BRIDGE message.
 *
 * @param bridge The bridge.
 * @return The message, as things stand.
 */
static mad_bridge_message describe(const mad_bridge *bridge) {
    mad_bridge_message message = {0};
    message.sender.id = bridge->config.id;
    message.sender.has_card = bridge->card.phase != MAD_CARD_ABSENT;
    // Nothing has given the settings back yet, so a card's settings are
    // always lost. They must not be reported as reset values instead.
    message.settings_lost = message.sender.has_card;
    message.card = bridge->card.identity;
    message.abilities = bridge->config.abilities;
    message.status = bridge->card.status;
    message.faults = bridge->card.faults;
    message.restarts = bridge->card.restarts;
    return message;
}

/**
 * Writes a BRIDGE frame without the parts whose changes wait for the next
 * regular message, so that two of them can be compared.
 *
 * @param message The message.
 * @param bytes Where to write it. Needs MAD_BRIDGE_FRAME_SIZE bytes.
 */
static void write_urgent_parts(mad_bridge_message message, uint8_t *bytes) {
    const uint16_t quiet = MAD_STATUS_SIGNAL | MAD_STATUS_CLIP;
    message.status = (uint16_t)(message.status & ~quiet);
    message.settings.gain_left = 0;
    message.settings.gain_right = 0;
    memset(message.settings.input_gain, 0, sizeof message.settings.input_gain);
    memset(message.settings.input_pan, 0, sizeof message.settings.input_pan);
    mad_write_bridge_frame(&message, bytes);
}

/**
 * Picks a random time for a message that an event has caused.
 *
 * @param bridge The bridge.
 * @param now When the event happened.
 * @return When to send the message.
 */
static mad_instant soon(mad_bridge *bridge, mad_instant now) {
    return mad_instant_after(now,
                             mad_random_below(&bridge->random, EVENT_SPREAD));
}

/**
 * Schedules a BRIDGE message if anything urgent in it has changed since
 * the last one.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
static void announce_changes(mad_bridge *bridge, mad_instant now) {
    if (!bridge->link_up || bridge->change_due.ns != MAD_NEVER) {
        return;
    }
    uint8_t current[MAD_BRIDGE_FRAME_SIZE];
    write_urgent_parts(describe(bridge), current);
    if (memcmp(current, bridge->announced, sizeof current) != 0) {
        bridge->change_due = soon(bridge, now);
    }
}

/**
 * Finds a peer, or makes room for a new one.
 *
 * @param bridge The bridge.
 * @param id The peer's bridge ID.
 * @return The peer, or NULL if there is no room.
 */
static mad_peer *find_or_add_peer(mad_bridge *bridge, mad_bridge_id id) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        if (mad_bridge_id_compare(bridge->peers[i].id, id) == 0) {
            return &bridge->peers[i];
        }
    }
    if (bridge->peer_count == MAD_PEERS_MAX) {
        return NULL;
    }
    mad_peer *peer = &bridge->peers[bridge->peer_count++];
    memset(peer, 0, sizeof *peer);
    peer->id = id;
    return peer;
}

/**
 * Takes a BRIDGE message.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param source The Ethernet address it came from.
 * @param header Its control header.
 * @param body What follows the header.
 */
static void take_bridge_message(mad_bridge *bridge, mad_instant now,
                                mad_bridge_id source,
                                const mad_control_header *header,
                                const uint8_t *body) {
    mad_bridge_message message = {0};
    const bool readable =
        header->version == MAD_PROTOCOL_VERSION
            ? mad_read_bridge_message(body, header->length, &message)
            : mad_read_sender(body, header->length, &message.sender);
    if (!readable || mad_bridge_id_compare(message.sender.id, source) != 0) {
        return;
    }
    mad_peer *peer = find_or_add_peer(bridge, source);
    if (peer != NULL) {
        peer->present = true;
        peer->last_heard = now;
        peer->version = header->version;
        peer->message = message;
    }
}

/**
 *
 */
void mad_bridge_start(mad_bridge *bridge, const mad_bridge_config *config) {
    memset(bridge, 0, sizeof *bridge);
    bridge->config = *config;
    bridge->random.state = config->seed;
    bridge->regular_due.ns = MAD_NEVER;
    bridge->change_due.ns = MAD_NEVER;
    mad_card_start(&bridge->card,
                   (uint16_t)(mad_random_next(&bridge->random) & UINT16_MAX));
}

/**
 *
 */
void mad_bridge_set_link(mad_bridge *bridge, mad_instant now, bool up) {
    if (up == bridge->link_up) {
        return;
    }
    bridge->link_up = up;
    if (up) {
        bridge->change_due = soon(bridge, now);
        bridge->regular_due = mad_instant_after(
            now, mad_random_below(&bridge->random, REGULAR_INTERVAL));
    } else {
        bridge->change_due.ns = MAD_NEVER;
        bridge->regular_due.ns = MAD_NEVER;
    }
}

/**
 *
 */
void mad_bridge_set_card_present(mad_bridge *bridge, mad_instant now,
                                 bool present) {
    mad_card_set_present(&bridge->card, now, present);
    announce_changes(bridge, now);
}

/**
 *
 */
void mad_bridge_card_done(mad_bridge *bridge, mad_instant now, bool answered,
                          const uint16_t *values) {
    mad_card_done(&bridge->card, now, answered, values);
    announce_changes(bridge, now);
}

/**
 *
 */
void mad_bridge_receive(mad_bridge *bridge, mad_instant now,
                        const uint8_t *bytes, size_t size) {
    mad_ethernet_frame frame;
    if (!mad_read_ethernet(bytes, size, &frame) ||
        mad_bridge_id_compare(frame.source, bridge->config.id) == 0) {
        return;
    }

    // Any frame shows that a known bridge is there, whatever it holds.
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        if (mad_bridge_id_compare(peer->id, frame.source) == 0) {
            peer->present = true;
            peer->last_heard = now;
        }
    }

    mad_control_header header;
    if (frame.ethertype != MAD_ETHERTYPE ||
        !mad_read_control_header(frame.payload, frame.payload_size, &header)) {
        return;
    }
    if (header.type == MAD_FRAME_REQUEST &&
        header.message == MAD_MESSAGE_BRIDGE) {
        take_bridge_message(bridge, now, frame.source, &header,
                            frame.payload + MAD_CONTROL_HEADER_SIZE);
    }
}

/**
 *
 */
bool mad_bridge_poll(mad_bridge *bridge, mad_instant now, mad_action *action) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        mad_peer *peer = &bridge->peers[i];
        if (mad_instant_reached(
                mad_instant_after(peer->last_heard, PEER_TIMEOUT), now)) {
            peer->present = false;
        }
    }

    if (mad_card_poll(&bridge->card, now, action)) {
        return true;
    }

    const bool regular = mad_instant_reached(bridge->regular_due, now);
    if (!regular && !mad_instant_reached(bridge->change_due, now)) {
        return false;
    }
    // Regular messages keep their own rhythm, whatever else is sent.
    while (mad_instant_reached(bridge->regular_due, now)) {
        bridge->regular_due =
            mad_instant_after(bridge->regular_due, REGULAR_INTERVAL);
    }
    bridge->change_due.ns = MAD_NEVER;

    const mad_bridge_message message = describe(bridge);
    write_urgent_parts(message, bridge->announced);
    action->kind = MAD_ACTION_SEND_FRAME;
    action->frame_size = mad_write_bridge_frame(&message, action->frame);
    return true;
}

/**
 *
 */
mad_instant mad_bridge_next_poll(const mad_bridge *bridge) {
    mad_instant next = mad_card_next_poll(&bridge->card);
    next = mad_instant_earlier(next, bridge->regular_due);
    next = mad_instant_earlier(next, bridge->change_due);
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        const mad_peer *peer = &bridge->peers[i];
        if (peer->present) {
            next = mad_instant_earlier(
                next, mad_instant_after(peer->last_heard, PEER_TIMEOUT));
        }
    }
    return next;
}

/**
 *
 */
const mad_peer *mad_bridge_find_peer(const mad_bridge *bridge,
                                     mad_bridge_id id) {
    for (size_t i = 0; i < bridge->peer_count; ++i) {
        if (mad_bridge_id_compare(bridge->peers[i].id, id) == 0) {
            return &bridge->peers[i];
        }
    }
    return NULL;
}
