#include "mad_bridge/types.h"

#include <string.h>

/**
 *
 */
int mad_bridge_id_compare(mad_bridge_id a, mad_bridge_id b) {
    return memcmp(a.bytes, b.bytes, MAD_BRIDGE_ID_SIZE);
}

/**
 *
 */
bool mad_bridge_id_is_none(mad_bridge_id id) {
    const mad_bridge_id none = {{0}};
    return mad_bridge_id_compare(id, none) == 0;
}

/**
 *
 */
mad_instant mad_instant_after(mad_instant from, uint64_t ns) {
    mad_instant later = {from.ns + ns};
    return later;
}

/**
 *
 */
bool mad_instant_reached(mad_instant due, mad_instant now) {
    return due.ns != MAD_NEVER && due.ns <= now.ns;
}

/**
 *
 */
mad_instant mad_instant_earlier(mad_instant a, mad_instant b) {
    return a.ns <= b.ns ? a : b;
}
