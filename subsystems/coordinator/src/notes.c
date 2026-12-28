#include "notes.h"

/**
 *
 */
mad_note mad_notes_get(const mad_note *notes, const mad_peers *peers,
                       const mad_peer *peer) {
    const mad_note *note = &notes[peer - peers->list];
    return mad_same_bridge(note->bridge, peer->id)
               ? *note
               : (mad_note){.bridge = peer->id};
}

/**
 *
 */
mad_note *mad_notes_of(mad_note *notes, const mad_peers *peers,
                       const mad_peer *peer) {
    mad_note *note = &notes[peer - peers->list];
    *note = mad_notes_get(notes, peers, peer);
    return note;
}
