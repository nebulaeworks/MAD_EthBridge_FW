/**
 * @file
 * Reading and writing big-endian numbers, and copying bytes.
 */

#pragma once

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/**
 * Copies bytes to where there is only room for so many. The two places may
 * overlap.
 *
 * @internal
 * Sanitizers don't notice a copy that runs into the next field of the same
 * struct, so this is for every copy whose size varies. Not having room is a
 * mistake in this library: it stops a build that has assert(), such as the
 * tests, and any other build leaves the bytes out.
 *
 * @param to Where to copy them.
 * @param room How many bytes fit there.
 * @param from The bytes.
 * @param size How many there are.
 * @return Whether they fitted.
 */
[[nodiscard]] static inline bool mad_copy(uint8_t *to, size_t room,
                                          const uint8_t *from, size_t size) {
    assert(size <= room);
    if (size > room) {
        return false;
    }
    memmove(to, from, size);
    return true;
}

/**
 * Writes a 16-bit number.
 *
 * @param at Where to write it.
 * @param value The number.
 */
static inline void mad_put_u16(uint8_t *at, uint16_t value) {
    at[0] = (uint8_t)(value >> 8);
    at[1] = (uint8_t)(value & 0xFF);
}

/**
 * Writes a 32-bit number.
 *
 * @param at Where to write it.
 * @param value The number.
 */
static inline void mad_put_u32(uint8_t *at, uint32_t value) {
    mad_put_u16(at, (uint16_t)(value >> 16));
    mad_put_u16(at + 2, (uint16_t)(value & 0xFFFF));
}

/**
 * Writes a 64-bit number.
 *
 * @param at Where to write it.
 * @param value The number.
 */
static inline void mad_put_u64(uint8_t *at, uint64_t value) {
    mad_put_u32(at, (uint32_t)(value >> 32));
    mad_put_u32(at + 4, (uint32_t)(value & UINT32_MAX));
}

/**
 * Reads a 16-bit number.
 *
 * @param at Where to read it.
 * @return The number.
 */
static inline uint16_t mad_get_u16(const uint8_t *at) {
    return (uint16_t)((at[0] << 8) | at[1]);
}

/**
 * Reads a 32-bit number.
 *
 * @param at Where to read it.
 * @return The number.
 */
static inline uint32_t mad_get_u32(const uint8_t *at) {
    return ((uint32_t)mad_get_u16(at) << 16) | mad_get_u16(at + 2);
}

/**
 * Reads a 64-bit number.
 *
 * @param at Where to read it.
 * @return The number.
 */
static inline uint64_t mad_get_u64(const uint8_t *at) {
    return ((uint64_t)mad_get_u32(at) << 32) | mad_get_u32(at + 4);
}
