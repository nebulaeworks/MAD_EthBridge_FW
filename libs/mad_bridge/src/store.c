#include "mad_bridge/store.h"

#include <string.h>

#include "bytes.h"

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
        memset(assembly->sizes, 0, sizeof assembly->sizes);
    }
    uint8_t *at = assembly->bytes + (size_t)part->part * MAD_STATE_PART_SIZE;
    if (assembly->sizes[part->part] == 0 &&
        mad_copy(at, MAD_STATE_PART_SIZE, part->data, part->size)) {
        assembly->sizes[part->part] = (uint16_t)part->size;
        assembly->arrived++;
    }
    return assembly->arrived == assembly->parts;
}

/**
 * @internal
 * Other bridges may split a state differently, so the parts are first moved
 * together.
 */
bool mad_store_finish(mad_store *store) {
    mad_assembly *assembly = &store->assembly;
    assembly->active = false;
    size_t size = 0;
    for (size_t part = 0; part < assembly->parts; ++part) {
        const uint8_t *from = assembly->bytes + part * MAD_STATE_PART_SIZE;
        if (!mad_copy(assembly->bytes + size, sizeof assembly->bytes - size,
                      from, assembly->sizes[part])) {
            return false;
        }
        size += assembly->sizes[part];
    }

    if ((mad_state_data_is_new(assembly->bytes, size) &&
         mad_store_is_established(store)) ||
        !mad_read_state(assembly->bytes, size, &store->next)) {
        return false;
    }
    store->next.version = assembly->version;
    store->next.apply_at = assembly->apply_at;
    store->next_waiting = true;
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
    if (!store->next_waiting) {
        store->next = store->current;
    }
    return &store->next;
}

/**
 *
 */
void mad_store_commit(mad_store *store) { store->next_waiting = true; }

/**
 *
 */
void mad_store_apply(mad_store *store) {
    store->current = store->next;
    store->next_waiting = false;
}
