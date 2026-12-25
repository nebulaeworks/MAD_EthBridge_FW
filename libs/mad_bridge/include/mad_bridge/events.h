/**
 * @file
 * What a bridge remembers about the events that it sends to controllers.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mad_bridge/host_registers.h"
#include "mad_bridge/state.h"
#include "mad_bridge/types.h"
#include "mad_bridge/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Interrupts of other cards that can wait for a bridge's own controller. */
constexpr size_t MAD_INTERRUPTS_MAX = 16;

/**
 * An event, as a controller's registers hold it.
 */
typedef struct mad_event {
    /** What has happened, see mad_event_type. */
    uint16_t type;

    /** The card that it is about, or MAD_HOST_HANDLE. */
    mad_handle card;

    /** The details. */
    uint16_t flags;
} mad_event;

/**
 * What a controller knows about a card that is there.
 */
typedef struct mad_told_card {
    /** The bridge that the card is plugged into. */
    mad_bridge_id bridge;

    /** Its card ID. */
    uint16_t id;

    /** Its handle. */
    mad_handle handle;

    /** Its restart count. */
    uint16_t restarts;

    /** Bit n is set for card fault reason n. */
    uint16_t faults;

    /** Whether the controller knows that it is READY. */
    bool is_added;
} mad_told_card;

/**
 * What a bridge's own controller has been told, and what it still has to be.
 */
typedef struct mad_events {
    /** Whether there is a controller that runs. */
    bool is_active;

    /** The controller's restart count. If it changes, everything here starts
     * again from what is there at the time. */
    uint16_t restarts;

    /** Whether there is an event to send. */
    bool has_event;

    /** Whether the card has been asked to take it. */
    bool is_asked;

    /** The event. */
    mad_event event;

    /** Whether the controller knows everything about one state. */
    bool is_settled;

    /** That state. */
    mad_state_version settled;

    /** The sample rate that it knows. */
    uint16_t rate;

    /** The HOST_STATUS that it knows. */
    uint16_t host_status;

    /** How many cards it knows. */
    uint16_t told_count;

    /** Those cards. */
    mad_told_card told[MAD_CARDS_MAX];

    /** How many interrupts wait for it. */
    uint8_t interrupt_count;

    /** Those interrupts, at most one entry for each card. */
    mad_card_event interrupts[MAD_INTERRUPTS_MAX];
} mad_events;

/**
 * The interrupts of a bridge's own card, on their way to one other controller.
 */
typedef struct mad_event_delivery {
    /** What to send next. Its flags are 0 if there is nothing. */
    mad_card_event waiting;

    /** Whether an EVENT message has been sent, or is about to be, that has not
     * been replied to. */
    bool is_active;

    /** What that one says. */
    mad_card_event event;

    /** Its REQUEST_ID, which stays the same if it is repeated. */
    uint16_t id;

    /** How many times it has been sent. */
    uint8_t sent;

    /** When to send it again, or give up. */
    mad_instant due;
} mad_event_delivery;

#ifdef __cplusplus
}
#endif
