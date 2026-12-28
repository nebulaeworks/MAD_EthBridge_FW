/**
 * @file notes.h
 * @brief What the coordinator keeps about each peer, in a note for each entry
 * of the list of peers.
 */

#pragma once

#include "coordinator/coordinator.h"

#include "peers/peers.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Reads the note for a peer. If it is about another bridge, it is empty.
 *
 * @internal
 * An entry of the list is given to another bridge once the list is full. What
 * was kept about the first one must not pass to the second.
 *
 * @param notes The notes, one for each entry of the list of peers.
 * @param peers The peers.
 * @param peer The peer, which is one of them.
 * @return A copy of its note.
 */
[[nodiscard]] mad_note mad_notes_get(const mad_note *notes,
                                     const mad_peers *peers,
                                     const mad_peer *peer);

/**
 * Finds the note for a peer to change, after clearing it if it is about
 * another bridge.
 *
 * @param notes The notes, one for each entry of the list of peers.
 * @param peers The peers.
 * @param peer The peer, which is one of them.
 * @return Its note.
 */
[[nodiscard]] mad_note *mad_notes_of(mad_note *notes, const mad_peers *peers,
                                     const mad_peer *peer);

#ifdef __cplusplus
}
#endif
