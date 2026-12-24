/**
 * @file
 * Reading and writing big-endian numbers.
 */

#pragma once

#include <stdint.h>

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
