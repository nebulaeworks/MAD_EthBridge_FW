/**
 * @file broadcast.h
 * @brief How the coordinator tells the other bridges that it is the
 * coordinator, and how it sends them the state.
 */

#pragma once

#include <stdint.h>

#include "coordinator/coordinator.h"

#include "base/types.h"
#include "card/action.h"
#include "state/state.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Begins to send a state that has just been published, in place of any that
 * was being sent.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @param now The current time.
 * @param link_up Whether the link is up. If it is not, nothing is sent.
 */
void mad_broadcast_begin(mad_broadcast *broadcast, mad_instant now,
                         bool link_up);

/**
 * Stops sending the state.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 */
void mad_broadcast_stop(mad_broadcast *broadcast);

/**
 * Notes that the link has changed. What was announced before says nothing
 * about who follows the coordinator now.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @param link_up Whether the link is up.
 * @param first The time of the first announcement, if the link is up.
 */
void mad_broadcast_change_link(mad_broadcast *broadcast, bool link_up,
                               mad_instant first);

/**
 * Whether an announcement is due.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @param now The current time.
 * @return Whether it is.
 */
[[nodiscard]] bool mad_broadcast_is_announcing(const mad_broadcast *broadcast,
                                               mad_instant now);

/**
 * Makes the announcement that is due, and notes it.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @param now The current time.
 * @param message What the coordinator says about itself.
 * @param action Where to put what to send.
 */
void mad_broadcast_announce(mad_broadcast *broadcast, mad_instant now,
                            const mad_coordinator_message *message,
                            mad_action *action);

/**
 * Makes the next part of the state, if one is due.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @param now The current time.
 * @param state The state that is held.
 * @param from The bridge that sends it.
 * @param action Where to put what to send.
 * @return Whether there is anything to send.
 */
[[nodiscard]] bool mad_broadcast_send_state(mad_broadcast *broadcast,
                                            mad_instant now,
                                            const mad_state *state,
                                            mad_bridge_id from,
                                            mad_action *action);

/**
 * The last announcement.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @return The announcement, or nullptr if there has been none since the link
 * last changed.
 */
[[nodiscard]] const mad_coordinator_message *
mad_broadcast_announced(const mad_broadcast *broadcast);

/**
 * When the next announcement or part of the state is due.
 *
 * @param broadcast What the coordinator remembers about what it sends.
 * @return The time, or never.
 */
[[nodiscard]] mad_instant
mad_broadcast_next_poll(const mad_broadcast *broadcast);

#ifdef __cplusplus
}
#endif
