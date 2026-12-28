#include "internal.h"

/** How many versions there can be. */
static constexpr size_t VERSIONS = UINT8_MAX + 1;

/**
 * The bridges that speak one version.
 */
typedef struct version_group {
    /** How many there are. */
    uint16_t count;

    /** Whether startup is complete for any of them. */
    bool is_running;
} version_group;

/**
 * Counts a bridge that speaks a version.
 *
 * @param group The version's group.
 * @param sender What the bridge says about itself.
 */
static void count_bridge(version_group *group, const mad_sender *sender) {
    ++group->count;
    group->is_running |= sender->startup_complete;
}

/**
 * @internal
 * This is worked out again and again, so it first makes sure that there is
 * another version at all.
 */
bool mad_versions_has_to_yield(const mad_bridge *bridge) {
    bool is_mixed = false;
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        is_mixed |= mad_peer_is_present_with(&bridge->peers.list[i],
                                             MAD_PEER_OTHER_VERSION);
    }
    if (!is_mixed) {
        return false;
    }

    version_group groups[VERSIONS] = {};
    const mad_bridge_message own = mad_bridge_describe(bridge);
    count_bridge(&groups[MAD_PROTOCOL_VERSION], &own.sender);
    for (size_t i = 0; i < bridge->peers.count; ++i) {
        const mad_peer *peer = &bridge->peers.list[i];
        if (peer->present) {
            count_bridge(&groups[peer->version], &peer->message.sender);
        }
    }
    size_t best = 0;
    for (size_t i = 1; i < VERSIONS; ++i) {
        const version_group *group = &groups[i];
        // The newer version wins if everything else is the same.
        const bool is_better = group->is_running != groups[best].is_running
                                   ? group->is_running
                                   : group->count >= groups[best].count;
        best = group->count > 0 && is_better ? i : best;
    }
    return best != MAD_PROTOCOL_VERSION;
}
