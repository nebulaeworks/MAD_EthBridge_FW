/**
 * @file
 * What a controller sees: the Host registers from section 10 of the MAD card
 * contract, those that the Ethernet transport adds in its section 9, and the
 * events from section 11 of the contract.
 */

#pragma once

#include <stdint.h>

/** What HOST_ID reads, which is "MA". */
constexpr uint16_t MAD_HOST_ID_VALUE = 0x4D41;

/**
 * Addresses of the Host registers.
 */
typedef enum mad_host_register : uint8_t {
    /** Always MAD_HOST_ID_VALUE. */
    MAD_HOST_REG_ID = 0x00,

    /** Firmware version of the bridge. */
    MAD_HOST_REG_VERSION = 0x02,

    /** Status flags, see mad_host_status_bit. */
    MAD_HOST_REG_STATUS = 0x04,

    /** Requested sample rate, 0 = automatic. */
    MAD_HOST_REG_RATE_REQUEST = 0x06,

    /** Current sample rate. */
    MAD_HOST_REG_RATE_IN_USE = 0x08,

    /** Write 1 to shut the system down. */
    MAD_HOST_REG_POWER_OFF = 0x0E,

    /** Contract version. */
    MAD_HOST_REG_CONTRACT = 0x20,

    /** Inputs provided to the selected card. */
    MAD_HOST_REG_T_INPUTS = 0x22,

    /** Transport features, see mad_transport_flag. */
    MAD_HOST_REG_T_FLAGS = 0x24,

    /** Rates supported at the selected card. */
    MAD_HOST_REG_T_RATES = 0x26,

    /** Longest delay in use, in microseconds. */
    MAD_HOST_REG_T_LATENCY = 0x28,

    /** The rates that every enabled audio card can use. */
    MAD_HOST_REG_COMMON_RATES = 0x2A,

    /** Handle of the controller that reads it. */
    MAD_HOST_REG_SELF_HANDLE = 0x2C,

    /** Lowest fault reason of the selected card, 0 = none. */
    MAD_HOST_REG_CARD_FAULT = 0x2E,

    /** How many cards are present. */
    MAD_HOST_REG_CARD_COUNT = 0x30,

    /** Selects a card. */
    MAD_HOST_REG_CARD_INDEX = 0x32,

    /** Handle of the selected card. */
    MAD_HOST_REG_CARD_HANDLE = 0x34,

    /** Selects the receiving card of a route. */
    MAD_HOST_REG_ROUTE_DEST = 0x36,

    /** Selects the input on that card. */
    MAD_HOST_REG_ROUTE_INPUT = 0x38,

    /** Selects the source to route there. Reads the current one. */
    MAD_HOST_REG_ROUTE_SOURCE = 0x3A,

    /** Write 1 to apply the route. Reads a mad_route_progress. */
    MAD_HOST_REG_ROUTE_APPLY = 0x3C,

    /** Requested frame size of the stream, 0 = automatic. */
    MAD_HOST_REG_SIZE_REQUEST = 0x40,

    /** Current frame size of the stream. */
    MAD_HOST_REG_SIZE_IN_USE = 0x42,

    /** Requested delay of the route in microseconds, 0 = automatic. */
    MAD_HOST_REG_DELAY_REQUEST = 0x44,

    /** Current delay of the route in microseconds. */
    MAD_HOST_REG_DELAY_IN_USE = 0x46,

    /** Align group of the input, 0 = none. */
    MAD_HOST_REG_ALIGN_GROUP = 0x48,

    /** Running count of the input's late frames. */
    MAD_HOST_REG_LATE_COUNT = 0x4A,

    /** Running count of its missing frames. */
    MAD_HOST_REG_LOST_COUNT = 0x4C,

    /** Its smallest margin in the last report, in microseconds. */
    MAD_HOST_REG_MARGIN = 0x4E,

    /** Why the input is not receiving, see mad_input_status. */
    MAD_HOST_REG_INPUT_STATUS = 0x50,

    /** Write 1 to turn the system on. */
    MAD_HOST_REG_POWER_ON = 0x52,

    /** Requested network time in microseconds, 0 = automatic. */
    MAD_HOST_REG_NETWORK_TIME = 0x54
} mad_host_register;

/**
 * Bits of T_FLAGS.
 */
typedef enum mad_transport_flag : uint16_t {
    /** Any stream can go to any input. */
    MAD_TRANSPORT_ROUTABLE = 1 << 0,

    /** The routes into each card all have equal delays. */
    MAD_TRANSPORT_ALIGNED = 1 << 1,

    /** Cards can be plugged in while the system runs. */
    MAD_TRANSPORT_HOT_PLUG = 1 << 3,

    /** V_AUX is supplied. */
    MAD_TRANSPORT_AUX_POWER = 1 << 4
} mad_transport_flag;

/**
 * What ROUTE_APPLY reads.
 */
typedef enum mad_route_progress : uint8_t {
    /** The last route is in place, or there was none. */
    MAD_ROUTE_DONE = 0,

    /** It is not in place yet. */
    MAD_ROUTE_BUSY = 1,

    /** It has been refused, or took too long. */
    MAD_ROUTE_REFUSED = 2
} mad_route_progress;

/**
 * What EVENT_TYPE can hold.
 */
typedef enum mad_event_type : uint16_t {
    /** A card has been added, or has restarted. */
    MAD_EVENT_CARD_ADDED = 1,

    /** A card has been removed. */
    MAD_EVENT_CARD_REMOVED = 2,

    /** A card has raised an interrupt. */
    MAD_EVENT_CARD_INTERRUPT = 3,

    /** The sample rate has changed. */
    MAD_EVENT_RATE_CHANGED = 4,

    /** HOST_STATUS has changed. */
    MAD_EVENT_HOST_STATUS = 5,

    /** A card has a fault, or none any more. */
    MAD_EVENT_CARD_FAULT = 6
} mad_event_type;
