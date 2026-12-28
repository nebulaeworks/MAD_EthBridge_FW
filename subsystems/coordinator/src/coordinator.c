#include <string.h>

#include "changes.h"
#include "parts.h"

/**
 *
 */
void mad_coordinator_forget_newcomers(mad_coordinator *coordinator,
                                      const mad_coordinator_world *world) {
    mad_setup_forget_newcomer(&coordinator->setup);
    for (size_t i = 0; i < world->peers->count; ++i) {
        mad_notes_of(coordinator->notes, world->peers, &world->peers->list[i])
            ->is_newcomer = false;
    }
}

/**
 *
 */
mad_setup_world
mad_coordinator_setup_world(mad_coordinator *coordinator,
                            const mad_coordinator_world *world) {
    return (mad_setup_world){.current = &world->store->current,
                             .peers = world->peers,
                             .notes = coordinator->notes,
                             .requests = world->requests,
                             .memory = world->memory,
                             .memory_world = world->memory_world,
                             .queue = &coordinator->queue,
                             .card = world->card,
                             .own = world->own,
                             .follows = world->follows,
                             .capacity =
                                 mad_places_capacity(&coordinator->places),
                             .link_up = world->link_up,
                             .next_waiting = world->store->next_waiting,
                             .now = world->now};
}

/**
 *
 */
mad_rate_world mad_coordinator_rate_world(const mad_coordinator *coordinator,
                                          const mad_coordinator_world *world) {
    return (mad_rate_world){.peers = world->peers,
                            .notes = coordinator->notes,
                            .memory = world->memory,
                            .memory_world = world->memory_world,
                            .queue = &coordinator->queue,
                            .own = world->own,
                            .own_is_newcomer =
                                mad_setup_own_is_newcomer(&coordinator->setup),
                            .now = world->now,
                            .next_waiting = world->store->next_waiting};
}

/**
 *
 */
void mad_coordinator_change_link(mad_coordinator *coordinator, bool link_up,
                                 mad_instant first) {
    mad_broadcast_change_link(&coordinator->broadcast, link_up, first);
}

/**
 *
 */
void mad_coordinator_start(mad_coordinator *coordinator, uint16_t session) {
    coordinator->session = session;
}

/**
 *
 */
void mad_coordinator_begin(mad_coordinator *coordinator,
                           const mad_coordinator_world *world,
                           mad_instant first) {
    mad_requests_cancel(world->requests, MAD_USER_SETUP);
    mad_store_drop_draft(world->store);
    mad_memory_begin_to_follow(world->memory);
    memset(coordinator, 0, offsetof(mad_coordinator, notes));
    mad_coordinator_forget_newcomers(coordinator, world);
    coordinator->since = world->now;
    coordinator->new_generation = true;
    coordinator->review_due = world->now;
    mad_coordinator_change_link(coordinator, world->link_up, first);
}

/**
 *
 */
void mad_coordinator_stop(mad_coordinator *coordinator,
                          const mad_coordinator_world *world) {
    mad_requests_cancel(world->requests, MAD_USER_SETUP);
    mad_store_drop_draft(world->store);
    mad_broadcast_stop(&coordinator->broadcast);
    mad_queue_clear(&coordinator->queue);
    mad_setup_forget_queued(&coordinator->setup);
}

/**
 *
 */
bool mad_coordinator_adopted(mad_coordinator *coordinator,
                             const mad_coordinator_world *world,
                             bool received) {
    coordinator->review_due = world->now;
    if (received) {
        // Bridges that only this state lists may not have been heard yet.
        coordinator->since = world->now;
        coordinator->new_generation = true;
        mad_coordinator_forget_newcomers(coordinator, world);
    }
    return !received;
}

/**
 * Says what the coordinator is, and who follows it.
 *
 * @param world What the coordinator depends on, with what the bridge says
 * about its own card.
 * @return What it says.
 */
static mad_coordinator_message describe(const mad_coordinator_world *world) {
    mad_coordinator_message message = {};
    message.sender = world->own->sender;
    message.held = mad_store_held(world->store)->version;
    message.followers = 1;
    for (size_t i = 0; i < world->peers->count; ++i) {
        const mad_peer *peer = &world->peers->list[i];
        if (mad_peer_is_present_with(peer, MAD_PEER_SAME_VERSION) &&
            mad_same_bridge(peer->message.follows, world->memory_world.own)) {
            ++message.followers;
        }
    }
    return message;
}

/**
 *
 */
mad_coordinator_message
mad_coordinator_announcement(const mad_coordinator *coordinator,
                             const mad_coordinator_world *world) {
    const mad_coordinator_message *last =
        mad_broadcast_announced(&coordinator->broadcast);
    return last != nullptr ? *last : describe(world);
}

/**
 *
 */
bool mad_coordinator_send(mad_coordinator *coordinator,
                          const mad_coordinator_world *world,
                          mad_frame *frame) {
    mad_broadcast *broadcast = &coordinator->broadcast;
    if (mad_broadcast_is_announcing(broadcast, world->now)) {
        const mad_coordinator_message message = describe(world);
        mad_broadcast_announce(broadcast, world->now, &message, frame);
        return true;
    }
    return mad_broadcast_send_state(broadcast, world->now,
                                    mad_store_held(world->store),
                                    world->memory_world.own, frame);
}

/**
 *
 */
mad_instant mad_coordinator_next_poll(const mad_coordinator *coordinator,
                                      bool reviews) {
    mad_instant next = mad_broadcast_next_poll(&coordinator->broadcast);
    if (reviews) {
        next = mad_instant_earlier(next, coordinator->review_due);
    }
    return next;
}

/**
 *
 */
void mad_coordinator_poll_setup(mad_coordinator *coordinator,
                                const mad_coordinator_world *world) {
    const mad_setup_world setup =
        mad_coordinator_setup_world(coordinator, world);
    if (mad_setup_poll(&coordinator->setup, &setup)) {
        coordinator->review_due = world->now;
    }
}

/**
 *
 */
mad_result mad_coordinator_write_card(mad_coordinator *coordinator,
                                      const mad_coordinator_world *world,
                                      const mad_state_card *entry,
                                      const mad_command *command) {
    if (!entry->present) {
        return MAD_RESULT_NO_ANSWER;
    }
    const mad_state *held = mad_store_held(world->store);
    const mad_card_change change = mad_changes_for_card(
        &coordinator->queue, held,
        mad_memory_find(world->memory, &world->memory_world, entry->bridge,
                        entry->card.id),
        entry, command);
    if (change.result != MAD_RESULT_SUCCESS) {
        return change.result;
    }
    if (change.is_changed && held->defaults_apply) {
        mad_changes_end_defaults(mad_store_draft(world->store));
    }
    coordinator->review_due = world->now;
    return MAD_RESULT_SUCCESS;
}

/**
 * Carries out what a write to the host asks of the coordinator.
 *
 * @param coordinator The coordinator's work.
 * @param change What the write did.
 */
static void follow_host_change(mad_coordinator *coordinator,
                               const mad_host_change *change) {
    mad_rate_ask(&coordinator->rate, change->has_rate);
    if (change->asks_power_on) {
        coordinator->power_on_due = true;
    }
    if (change->asks_power_off) {
        coordinator->power_on_due = false;
    }
}

/**
 *
 */
mad_result mad_coordinator_write_host(mad_coordinator *coordinator,
                                      const mad_coordinator_world *world,
                                      const mad_command *command) {
    mad_store *store = world->store;
    const bool had_draft = store->has_draft;
    const mad_host_change change = mad_changes_for_host(
        mad_store_draft(store), mad_places_capacity(&coordinator->places),
        command);
    if (!change.is_refused) {
        follow_host_change(coordinator, &change);
    }
    if (change.is_changed || coordinator->power_on_due) {
        coordinator->review_due = world->now;
    }
    if (!change.is_changed && !had_draft) {
        mad_store_drop_draft(store);
    }
    return change.is_refused ? MAD_RESULT_REFUSED : MAD_RESULT_SUCCESS;
}

/**
 *
 */
void mad_coordinator_ask_power_on(mad_coordinator *coordinator) {
    coordinator->power_on_due = true;
}

/**
 *
 */
void mad_coordinator_ask_new_generation(mad_coordinator *coordinator) {
    coordinator->new_generation = true;
}
