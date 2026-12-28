#include "state/store.h"

#include <string.h>

#include "data.h"
#include "wire/bytes.h"

/**
 *
 */
const mad_state *mad_store_held(const mad_store *store) {
    return store->next_waiting ? &store->next : &store->current;
}

/**
 *
 */
bool mad_store_is_established(const mad_store *store) {
    const mad_state *held = mad_store_held(store);
    return !mad_state_version_is_none(held->version) && !held->is_new;
}

/**
 *
 */
bool mad_store_take_part(mad_store *store, const mad_state_part *part,
                         uint16_t request_id) {
    mad_assembly *assembly = &store->assembly;
    if (part->parts > MAD_STATE_PARTS_MAX) {
        return false;
    }
    if (!assembly->active || assembly->request_id != request_id ||
        assembly->parts != part->parts ||
        !mad_state_version_equal(assembly->version, part->version)) {
        assembly->active = true;
        assembly->version = part->version;
        assembly->request_id = request_id;
        assembly->apply_at = part->apply_at;
        assembly->parts = part->parts;
        assembly->arrived = 0;
        assembly->size = 0;
        memset(assembly->has_part, 0, sizeof assembly->has_part);
    }
    uint8_t *at = assembly->bytes + (size_t)part->part * MAD_STATE_PART_SIZE;
    if (!assembly->has_part[part->part] &&
        mad_copy(at, MAD_STATE_PART_SIZE, part->data, part->size)) {
        assembly->has_part[part->part] = true;
        assembly->size += part->size;
        assembly->arrived++;
    }
    return assembly->arrived == assembly->parts;
}

/**
 *
 */
bool mad_store_finish(mad_store *store) {
    mad_assembly *assembly = &store->assembly;
    assembly->active = false;
    if ((mad_state_data_is_new(assembly->bytes, assembly->size) &&
         mad_store_is_established(store)) ||
        !mad_read_state(assembly->bytes, assembly->size, &store->next)) {
        return false;
    }
    store->next.version = assembly->version;
    store->next.apply_at = assembly->apply_at;
    store->next_waiting = true;
    // A draft was about the state that this one replaces.
    store->has_draft = false;
    return true;
}

/**
 *
 */
void mad_store_abandon(mad_store *store) { store->assembly.active = false; }

/**
 *
 */
mad_state *mad_store_draft(mad_store *store) {
    if (!store->has_draft) {
        store->draft = *mad_store_held(store);
        store->has_draft = true;
    }
    return &store->draft;
}

/**
 *
 */
void mad_store_commit(mad_store *store) {
    store->next = store->draft;
    store->next_waiting = true;
    store->has_draft = false;
}

/**
 *
 */
void mad_store_drop_draft(mad_store *store) { store->has_draft = false; }

/**
 *
 */
void mad_store_apply(mad_store *store) {
    store->current = store->next;
    store->next_waiting = false;
}
