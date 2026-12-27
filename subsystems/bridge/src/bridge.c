#include "bridge/bridge.h"

#include <stdint.h>
#include <string.h>

#include "base/time_units.h"
#include "contract/registers.h"
#include "internal.h"
#include "wire/frame.h"

/** How often each bridge sends a BRIDGE message. */
static constexpr uint64_t REGULAR_INTERVAL = 1 * MAD_SECOND;

/** A change that applies further ahead than this was timed by a clock that
 * does not agree with this one. */
static constexpr uint64_t APPLY_AHEAD_MAX = 1 * MAD_SECOND;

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
    write_urgent_parts(mad_bridge_describe(bridge), current);
    if (memcmp(current, bridge->announced, sizeof current) != 0) {
        bridge->change_due = mad_bridge_soon(bridge, now);
    }
}

/**
 * Remembers the highest generation number that has been heard.
 *
 * @param bridge The bridge.
 * @param version A version that has been heard.
 */
static void note_generation(mad_bridge *bridge, mad_state_version version) {
    if (mad_generation_higher(version.generation,
                              bridge->coordination.highest_generation)) {
        bridge->coordination.highest_generation = version.generation;
    }
}

/**
 * Notes that a peer has just been heard.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param peer The peer.
 */
static void hear(mad_bridge *bridge, mad_instant now, mad_peer *peer) {
    if (mad_peer_hear(peer, now)) {
        bridge->coordination.last_arrival = now;
    }
    mad_clock_hear(&bridge->clock, now, peer->message.synchronised);
    if (mad_peer_counts(peer)) {
        mad_following_hear(bridge, now);
    }
}

/**
 * Takes a BRIDGE message.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param source The MAC address it came from.
 * @param header Its control header.
 * @param body What follows the header.
 */
static void take_bridge_message(mad_bridge *bridge, mad_instant now,
                                mad_bridge_id source,
                                const mad_control_header *header,
                                const uint8_t *body) {
    mad_bridge_message message = {};
    const bool own_version = header->version == MAD_PROTOCOL_VERSION;
    const bool readable =
        own_version ? mad_read_bridge_message(body, header->length, &message)
                    : mad_read_sender(body, header->length, &message.sender);
    if (!readable || !mad_same_bridge(message.sender.id, source)) {
        return;
    }
    mad_peer *peer = mad_peers_find_or_add(
        &bridge->peers, mad_store_held(&bridge->store), &message.sender,
        mad_same_bridge(message.follows, source));
    if (peer == nullptr) {
        return;
    }
    peer->version = header->version;
    peer->described = own_version;
    peer->message = message;
    note_generation(bridge, message.held);
    hear(bridge, now, peer);
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    if (!mad_sync_keeps_state(&sync, now)) {
        const mad_memory_world world = mad_bridge_memory_world(bridge);
        mad_memory_hear(&bridge->memory, &world, peer,
                        mad_follower_follows(&bridge->coordination.follower));
    }
}

/**
 * Takes a COORDINATOR message.
 *
 * @internal
 * It is newer than the sender's last BRIDGE message, so what the two have
 * in common is updated there as well.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param source The MAC address it came from.
 * @param header Its control header.
 * @param body What follows the header.
 */
static void take_coordinator_message(mad_bridge *bridge, mad_instant now,
                                     mad_bridge_id source,
                                     const mad_control_header *header,
                                     const uint8_t *body) {
    mad_coordinator_message message = {};
    if (header->version != MAD_PROTOCOL_VERSION ||
        !mad_read_coordinator_message(body, header->length, &message) ||
        !mad_same_bridge(message.sender.id, source)) {
        return;
    }
    mad_peer *peer = mad_peers_find_or_add(
        &bridge->peers, mad_store_held(&bridge->store), &message.sender, true);
    if (peer == nullptr) {
        return;
    }
    peer->version = header->version;
    peer->announced_at = now;
    peer->announcement = message;
    peer->message.sender = message.sender;
    peer->message.held = message.held;
    peer->message.follows = source;
    note_generation(bridge, message.held);
    hear(bridge, now, peer);
    mad_following_take_announcement(bridge, now, peer);
}

/**
 * How long until the waiting state applies.
 *
 * @param bridge The bridge, which must have one waiting.
 * @param now The current time.
 * @return The time left in nanoseconds, or 0 if it applies now.
 */
static uint64_t time_to_apply(const mad_bridge *bridge, mad_instant now) {
    const uint64_t left = bridge->store.next.apply_at.ns -
                          mad_clock_shared(&bridge->clock, now).ns;
    // A time that has passed wraps round, and is far ahead as well.
    return left > APPLY_AHEAD_MAX ? 0 : left;
}

/**
 * Tells the coordinator's part how asking a peer for its state went. Other
 * bridges have nothing to do when that ends.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param outcome How it went, if it has ended.
 */
static void pass_on(mad_bridge *bridge, mad_instant now,
                    mad_sync_result result) {
    if (result.outcome == MAD_SYNC_NOT_ENDED ||
        !mad_bridge_is_coordinator(bridge)) {
        return;
    }
    if (result.outcome == MAD_SYNC_TOO_LARGE) {
        mad_bridge_coordinator_stop(bridge);
    } else {
        mad_bridge_coordinator_adopted(bridge, now, result.from,
                                       result.outcome == MAD_SYNC_RECEIVED);
    }
}

/**
 * Does what is due in the exchange of states.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
static void poll_sync(mad_bridge *bridge, mad_instant now) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    pass_on(bridge, now, mad_sync_poll(&sync, now));
}

/**
 * Writes a request or part of a reply in the exchange of states, if one is
 * due.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param frame Where to put it.
 * @return Whether there was anything to send.
 */
static bool send_sync(mad_bridge *bridge, mad_instant now, mad_frame *frame) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    return mad_sync_send(&sync, now, frame);
}

/**
 * Takes a COMMAND message.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param source The MAC address it came from.
 * @param header Its control header.
 * @param body What follows the header.
 */
static void take_command_message(mad_bridge *bridge, mad_instant now,
                                 mad_bridge_id source,
                                 const mad_control_header *header,
                                 const uint8_t *body) {
    if (header->type == MAD_FRAME_REPLY) {
        mad_requests_take_reply(&bridge->requests, source, header, body);
        return;
    }
    mad_command command;
    if (header->type != MAD_FRAME_REQUEST ||
        !mad_read_command(body, header->length, &command)) {
        return;
    }
    uint8_t place;
    if (mad_requests_take_request(&bridge->requests, now, source, header,
                                  &place)) {
        const mad_asker asker = {place};
        mad_card_jobs_carry_out(bridge, now, asker, source, &command);
    }
}

/**
 * Takes a STATE or GET_STATE message, and ignores any other kind.
 *
 * @param bridge The bridge that heard it.
 * @param now The current time.
 * @param source The MAC address it came from.
 * @param header Its control header.
 * @param body What follows the header.
 */
static void take_state_message(mad_bridge *bridge, mad_instant now,
                               mad_bridge_id source,
                               const mad_control_header *header,
                               const uint8_t *body) {
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    pass_on(bridge, now, mad_sync_take(&sync, now, source, header, body));
}

/**
 *
 */
size_t mad_bridge_size(void) { return sizeof(mad_bridge); }

/**
 * @internal
 * Anything else that is in the memory is lost. Memory that is too small, or
 * not aligned, is refused, because nothing else can tell the caller.
 */
mad_bridge *mad_bridge_start(void *memory, size_t size, mad_instant now,
                             const mad_bridge_config *config) {
    if (memory == nullptr || size < sizeof(mad_bridge) ||
        (uintptr_t)memory % alignof(max_align_t) != 0) {
        return nullptr;
    }
    mad_bridge *bridge = memory;
    memset(bridge, 0, sizeof *bridge);
    bridge->config = *config;
    uint8_t *capacity = &bridge->config.abilities.capacity;
    if (*capacity == 0 || *capacity > MAD_CAPACITY) {
        *capacity = MAD_CAPACITY;
    }
    bridge->power.turns_on = config->is_power_on;
    bridge->random.state = config->seed;
    bridge->regular_due.ns = MAD_NEVER;
    bridge->change_due.ns = MAD_NEVER;
    const mad_sync_context sync = mad_bridge_sync_context(bridge);
    mad_sync_cancel(&sync);
    mad_requests_start(
        &bridge->requests,
        (uint16_t)(mad_random_next(&bridge->random) & UINT16_MAX));
    mad_following_start(bridge, now);
    mad_card_start(&bridge->card,
                   (uint16_t)(mad_random_next(&bridge->random) & UINT16_MAX));
    bridge->coordination.session =
        (uint16_t)(mad_random_next(&bridge->random) & UINT16_MAX);
    mad_streams_start(
        &bridge->streams,
        mad_instant_after(
            now, mad_random_below(&bridge->random, MAD_REPORT_INTERVAL)));
    return bridge;
}

/**
 *
 */
void mad_bridge_set_link(mad_bridge *bridge, mad_instant now, bool up) {
    if (up == bridge->link_up) {
        return;
    }
    bridge->link_up = up;
    mad_requests_set_link(&bridge->requests, up);
    mad_streams_change_link(&bridge->streams);
    if (up) {
        bridge->change_due = mad_bridge_soon(bridge, now);
        bridge->regular_due = mad_instant_after(
            now, mad_random_below(&bridge->random, REGULAR_INTERVAL));
    } else {
        bridge->change_due.ns = MAD_NEVER;
        bridge->regular_due.ns = MAD_NEVER;
        mad_clock_lose_link(&bridge->clock);
        const mad_sync_context sync = mad_bridge_sync_context(bridge);
        mad_sync_lose_link(&sync);
        mad_peers_lose_link(&bridge->peers);
    }
    mad_bridge_coordinator_change_link(bridge, now);
}

/**
 *
 */
void mad_bridge_set_clock(mad_bridge *bridge, mad_instant now,
                          mad_shared_time shared, bool locked) {
    if (mad_clock_set(&bridge->clock, now, shared, locked)) {
        mad_card_realign(&bridge->card);
    }
}

/**
 *
 */
void mad_bridge_set_card_present(mad_bridge *bridge, mad_instant now,
                                 bool present) {
    mad_card_set_present(&bridge->card, now, present);
}

/**
 *
 */
void mad_bridge_set_card_interrupt(mad_bridge *bridge, mad_instant now,
                                   bool low) {
    mad_card_set_interrupt(&bridge->card, now, low);
}

/**
 *
 */
void mad_bridge_card_done(mad_bridge *bridge, mad_instant now, bool answered,
                          const uint16_t *values) {
    mad_card_done(&bridge->card, now, answered, values);
}

/**
 *
 */
void mad_bridge_audio_report(mad_bridge *bridge, mad_instant now,
                             const mad_audio_report *report) {
    const mad_streams_world world = mad_bridge_streams_world(bridge, now);
    mad_streams_take_own(&bridge->streams, &world, report);
}

/**
 *
 */
void mad_bridge_receive(mad_bridge *bridge, mad_instant now,
                        const uint8_t *bytes, size_t size) {
    mad_ethernet_frame frame;
    if (!mad_read_ethernet(bytes, size, &frame) ||
        mad_same_bridge(frame.source, bridge->config.id)) {
        return;
    }

    // Any frame shows that a known bridge is there, whatever it holds.
    mad_peer *peer = mad_peers_find(&bridge->peers, frame.source);
    if (peer != nullptr) {
        hear(bridge, now, peer);
    }

    // A switch sends a frame to every port if it does not know the way, so
    // this may be a message for another bridge.
    mad_control_header header;
    if (frame.ethertype != MAD_ETHERTYPE ||
        !(mad_same_bridge(frame.destination, bridge->config.id) ||
          mad_same_bridge(frame.destination, MAD_CONTROL_TO_ALL)) ||
        !mad_read_control_header(frame.payload, frame.payload_size, &header)) {
        return;
    }
    const uint8_t *body = frame.payload + MAD_CONTROL_HEADER_SIZE;
    const bool request = header.type == MAD_FRAME_REQUEST;
    if (request && header.message == MAD_MESSAGE_BRIDGE) {
        take_bridge_message(bridge, now, frame.source, &header, body);
    } else if (request && header.message == MAD_MESSAGE_COORDINATOR) {
        take_coordinator_message(bridge, now, frame.source, &header, body);
    } else if (header.version != MAD_PROTOCOL_VERSION) {
        // The rest differs between versions.
        return;
    } else if (header.message == MAD_MESSAGE_COMMAND) {
        take_command_message(bridge, now, frame.source, &header, body);
    } else if (header.message == MAD_MESSAGE_EVENT) {
        mad_interrupts_take_message(bridge, now, frame.source, &header, body);
    } else if (header.message == MAD_MESSAGE_REPORT) {
        const mad_streams_world world = mad_bridge_streams_world(bridge, now);
        mad_streams_take_message(&bridge->streams, &world, frame.source,
                                 &header, body);
    } else {
        take_state_message(bridge, now, frame.source, &header, body);
    }
}

/**
 * Notes that a BRIDGE message is being sent, and plans the next one if the
 * bridge still has to repeat it for a new coordinator.
 *
 * @param bridge The bridge.
 * @param now The current time.
 */
static void count_introduction(mad_bridge *bridge, mad_instant now) {
    mad_sync_introduced(&bridge->coordination.sync);
    bridge->change_due.ns = MAD_NEVER;
    if (mad_bridge_introduces_itself(bridge)) {
        bridge->change_due = mad_bridge_soon(bridge, now);
    }
}

/**
 * Finds the next thing to do for the bridge's audio or card.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param action Where to put it.
 * @return Whether there was anything to do.
 */
static bool poll_local(mad_bridge *bridge, mad_instant now,
                       mad_action *action) {
    const mad_streams_world world = mad_bridge_streams_world(bridge, now);
    if (mad_streams_new_plan(&bridge->streams, &world, &action->plan)) {
        action->kind = MAD_ACTION_AUDIO_PLAN;
        return true;
    }
    if (mad_streams_report_is_due(&bridge->streams, now)) {
        action->kind = MAD_ACTION_AUDIO_REPORT;
        return true;
    }
    if (mad_card_poll(&bridge->card, now, &action->card)) {
        action->kind = MAD_ACTION_CARD;
        return true;
    }
    return false;
}

/**
 * Writes the next frame that one of the parts of the bridge has to send, other
 * than the BRIDGE message.
 *
 * @param bridge The bridge.
 * @param now The current time.
 * @param frame Where to put it.
 * @return Whether there was one.
 */
static bool write_frame(mad_bridge *bridge, mad_instant now, mad_frame *frame) {
    return mad_bridge_coordinator_send(bridge, now, frame) ||
           send_sync(bridge, now, frame) ||
           mad_requests_send(&bridge->requests, bridge->config.id, now,
                             frame) ||
           mad_streams_send(&bridge->streams, bridge->config.id, frame);
}

/**
 *
 */
bool mad_bridge_poll(mad_bridge *bridge, mad_instant now, mad_action *action) {
    mad_peers_poll(&bridge->peers, now);
    mad_clock_poll(&bridge->clock, now);
    mad_following_poll(bridge, now);
    poll_sync(bridge, now);
    mad_requests_poll(&bridge->requests, now);
    mad_bridge_poll_setup(bridge, now);
    mad_card_jobs_finish(bridge);
    mad_card_jobs_serve_controller(bridge, now);
    mad_own_card_poll(bridge);
    mad_bridge_coordinator_poll(bridge, now);
    if (bridge->store.next_waiting && time_to_apply(bridge, now) == 0) {
        mad_power_apply_state(bridge, now);
    }
    mad_power_poll(bridge, now);
    mad_interrupts_poll(bridge, now);
    mad_card_jobs_begin(bridge, now);
    mad_own_card_give_orders(bridge);
    announce_changes(bridge, now);

    if (poll_local(bridge, now, action)) {
        return true;
    }
    if (!bridge->link_up) {
        return false;
    }
    action->kind = MAD_ACTION_SEND_FRAME;
    if (write_frame(bridge, now, &action->frame)) {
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
    count_introduction(bridge, now);

    const mad_bridge_message message = mad_bridge_describe(bridge);
    write_urgent_parts(message, bridge->announced);
    action->frame.size = mad_write_bridge_frame(&message, action->frame.bytes);
    return true;
}

/**
 *
 */
mad_instant mad_bridge_next_poll(const mad_bridge *bridge) {
    mad_instant next = mad_card_next_poll(&bridge->card);
    next = mad_instant_earlier(next, bridge->regular_due);
    next = mad_instant_earlier(next, bridge->change_due);
    next = mad_instant_earlier(next, mad_streams_next_poll(&bridge->streams));
    next = mad_instant_earlier(next, mad_peers_next_poll(&bridge->peers));
    next = mad_instant_earlier(next, mad_clock_next_poll(&bridge->clock));
    next = mad_instant_earlier(next, mad_following_next_poll(bridge));
    next = mad_instant_earlier(next,
                               mad_sync_next_poll(&bridge->coordination.sync));
    next = mad_instant_earlier(next, mad_requests_next_poll(&bridge->requests));
    next = mad_instant_earlier(next,
                               mad_controller_next_poll(&bridge->controller));
    next = mad_instant_earlier(next, mad_power_next_poll(bridge));
    next = mad_instant_earlier(next, mad_bridge_coordinator_next_poll(bridge));
    if (bridge->store.next_waiting) {
        // mad_bridge_poll() has already applied any whose time has passed.
        const mad_instant due = {bridge->store.next.apply_at.ns -
                                 bridge->clock.offset};
        next = mad_instant_earlier(next, due);
    }
    return next;
}
