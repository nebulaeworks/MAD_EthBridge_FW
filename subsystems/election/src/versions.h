/**
 * @file versions.h
 * @brief Which version of the protocol the bridges that run the system speak.
 */

#pragma once

#include "peers/peers.h"
#include "wire/wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Whether bridges of another version run the system, so that those of this one
 * have to stay out of it.
 *
 * @param peers The peers.
 * @param own What the bridge says about itself.
 * @return Whether they do.
 */
[[nodiscard]] bool mad_versions_has_to_yield(const mad_peers *peers,
                                             const mad_sender *own);

#ifdef __cplusplus
}
#endif
