/**
 * @file
 * How long bridges wait, and how often they try, when they send messages to
 * each other. More than one part relies on these.
 */

#pragma once

#include <stdint.h>

#include "base/time_units.h"

/** How long to wait for a reply before sending a command, an event or a
 * request again. */
constexpr uint64_t MAD_REPLY_TIMEOUT = 20 * MAD_MS;

/** How many times to send a command, an event or a request in all: once, then
 * three times more. */
constexpr uint8_t MAD_TRIES = 4;

/** Time between the parts of a message. */
constexpr uint64_t MAD_PART_INTERVAL = 1 * MAD_MS;

/** Messages caused by the same event are spread over this long. */
constexpr uint64_t MAD_EVENT_SPREAD = 10 * MAD_MS;
