/**
 * @file
 * @test
 * Two bridges on a network where anything can happen. The fuzzer chooses
 * what does, looking for something that makes a bridge misuse memory, send
 * memory that was never written, or never finish. Each bridge must also be
 * able to read whatever the other sends, and once the network works again they
 * must agree on a coordinator and on the shared state, and have completed every
 * command that a controller has shown them.
 *
 * This is C, like the library, because MemorySanitizer needs everything that
 * runs to be compiled with it, and the C++ standard library is not.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "mad_bridge/inside.h"

#if defined(__has_feature)
#if __has_feature(memory_sanitizer)
#include <sanitizer/msan_interface.h>
/** Whether MemorySanitizer is watching. */
#define CHECKS_INITIALIZED 1
#endif
#endif

/**
 * @defgroup mad_bridge_test_fuzz Fuzz tests
 * @ingroup mad_bridge_test
 * Fuzz tests: each looks for input that makes the C library go wrong.
 * @{
 */

/** How many bridges there are. */
static constexpr size_t BRIDGES = 2;

/** The largest Ethernet frame, without its checksum. The protocol's own frames
 * are smaller, but others can send this much. */
static constexpr size_t FRAME_MAX = 1514;

/** Bytes in a state's system values, and in each of its entries. */
static constexpr size_t SYSTEM_SIZE = 16;
static constexpr size_t CARD_SIZE = 40;
static constexpr size_t ROUTE_SIZE = 12;
static constexpr size_t SETTINGS_SIZE = 72;

/** Bytes before the data in a STATE message. */
static constexpr size_t PART_HEADER_SIZE = 28;

/** Registers that a card has room for. */
static constexpr size_t REGISTERS = 128;

/** Inputs that each bridge provides. */
static constexpr uint8_t INPUTS = 2;

/** Slots for each of them. That is less than the longest delay needs, so that
 * samples also arrive that there is no room for. */
static constexpr size_t SLOTS = 256;

/** The most samples that are played at a time. */
static constexpr size_t BLOCK_MAX = 48;

/** Frames that can be on their way at once. Any more are lost. */
static constexpr size_t QUEUE_SIZE = 32;

/** More actions than this, all at the same time, never end. */
static constexpr int ACTIONS_MAX = 10000;

/** The most bytes of a state that fit in a frame of FRAME_MAX. */
static constexpr size_t PART_SIZE_MAX = FRAME_MAX - MAD_ETHERNET_HEADER_SIZE -
                                        MAD_CONTROL_HEADER_SIZE -
                                        PART_HEADER_SIZE;

/** How long the bridges have to agree once the network works again. The slowest
 * thing they wait for is each other's clocks, for 10 seconds. */
static constexpr uint64_t TIME_TO_AGREE = 20'000'000'000;

/** How long the bridges take to choose a coordinator when they start. */
static constexpr uint64_t TIME_TO_MEET = 4'000'000'000;

/** One microsecond, in nanoseconds. */
static constexpr uint64_t US = 1000;

/** One second, in nanoseconds. */
static constexpr uint64_t SECOND = 1000000000;

/**
 * What the fuzzer can have happen next.
 */
enum event {
    /** A frame arrives that is made of any bytes at all. */
    EVENT_BYTES,

    /** A frame arrives with a valid header and any body. */
    EVENT_MESSAGE,

    /** A whole STATE arrives, in parts, with any contents. */
    EVENT_STATE,

    /** Messages arrive from bridges that are heard this once. */
    EVENT_STRANGERS,

    /** A proper command arrives for a bridge's card. */
    EVENT_COMMAND,

    /** The last frame that the other bridge sent arrives, damaged. */
    EVENT_DAMAGED,

    /** Both bridges run for a while, and hear each other. */
    EVENT_TRAFFIC,

    /** Time passes in one step, with nothing heard. */
    EVENT_SILENCE,

    /** A cable is plugged in or pulled out. */
    EVENT_LINK,

    /** A card is plugged in or pulled out. */
    EVENT_CARD,

    /** The shared time changes. */
    EVENT_CLOCK,

    /** A controller shows a command, or raises other interrupts. */
    EVENT_MAILBOX,

    /** An audio frame arrives that mostly makes sense. */
    EVENT_AUDIO,

    /** A card plays and sends some samples. */
    EVENT_PLAY,

    /** How many kinds there are. */
    EVENT_COUNT
};

/**
 * What the fuzzer has chosen and has not been used yet.
 */
typedef struct fuzz_input {
    /** The next byte. */
    const uint8_t *data;

    /** How many there are. */
    size_t size;
} fuzz_input;

/**
 * A frame that a bridge has sent.
 */
typedef struct sent_frame {
    /** Which bridge sent it. */
    size_t from;

    /** Bytes in it. */
    size_t size;

    /** The frame. */
    uint8_t bytes[MAD_CONTROL_FRAME_MAX];
} sent_frame;

/**
 * A controller card that does what it should, apart from what it shows in its
 * mailbox. Any other card answers at random.
 */
typedef struct controller_card {
    /** Whether the bridge has one. */
    bool is_used;

    /** Its registers, by address divided by 2. */
    uint16_t registers[REGISTERS];
} controller_card;

/**
 * The audio of a bridge, and the clocks that it runs on.
 */
typedef struct audio_side {
    /** The audio. */
    mad_audio audio;

    /** Its slots. */
    mad_audio_slot *slots;

    /** How far shared time is ahead of the bridge's own clock. */
    uint64_t shared_offset;

    /** How far the audio clocks are. Only starting them changes that. */
    uint64_t clock_offset;

    /** The rate of the audio clocks, or 0 if they are stopped. */
    uint16_t rate;

    /** The next LRCLK period to play. */
    uint64_t period;
} audio_side;

/**
 * The bridges and what is between them.
 */
typedef struct fuzz_network {
    /** The bridges. */
    mad_bridge *bridges[BRIDGES];

    /** Whether each has a card. */
    bool has_card[BRIDGES];

    /** Those cards, if they are controllers. */
    controller_card controllers[BRIDGES];

    /** The audio of each bridge. */
    audio_side *audio[BRIDGES];

    /** The time, which both bridges' own clocks agree on. */
    mad_instant now;

    /** What is left of the fuzzer's choices. */
    fuzz_input input;

    /** The last frame that each bridge sent. */
    sent_frame last[BRIDGES];

    /** Entries in use in queue. */
    size_t queued;

    /** Frames that have been sent and not delivered. */
    sent_frame queue[QUEUE_SIZE];
} fuzz_network;

/**
 * Takes the fuzzer's next choice.
 *
 * @param input What is left.
 * @return The choice, or 0 if none is left.
 */
static uint8_t take(fuzz_input *input) {
    if (input->size == 0) {
        return 0;
    }
    --input->size;
    return *input->data++;
}

/**
 * Takes a choice between more than 256 things.
 *
 * @param input What is left.
 * @return The choice.
 */
static uint16_t take_u16(fuzz_input *input) {
    const unsigned high = take(input);
    return (uint16_t)((high << 8U) | take(input));
}

/**
 * Stops the test if something that always holds does not.
 *
 * @param holds Whether it does.
 */
static void require(bool holds) {
    if (!holds) {
        abort();
    }
}

/**
 * Checks that a bridge could read a frame that another has sent.
 *
 * @param bytes The frame.
 * @param size How many bytes it has.
 */
static void check_readable(const uint8_t *bytes, size_t size) {
    mad_ethernet_frame frame;
    mad_control_header header;
    require(mad_read_ethernet(bytes, size, &frame));
    require(frame.ethertype == MAD_ETHERTYPE);
    require(
        mad_read_control_header(frame.payload, frame.payload_size, &header));
    require(header.version == MAD_PROTOCOL_VERSION);

    const uint8_t *body = frame.payload + MAD_CONTROL_HEADER_SIZE;
    if (header.message == MAD_MESSAGE_BRIDGE) {
        mad_bridge_message message;
        require(mad_read_bridge_message(body, header.length, &message));
    } else if (header.message == MAD_MESSAGE_COORDINATOR) {
        mad_coordinator_message message;
        require(mad_read_coordinator_message(body, header.length, &message));
    } else if (header.message == MAD_MESSAGE_COMMAND) {
        mad_command command;
        require(header.type == MAD_FRAME_REPLY
                    ? header.length <= 2 * (size_t)MAD_VALUES_MAX
                    : mad_read_command(body, header.length, &command));
    } else if (header.message == MAD_MESSAGE_EVENT) {
        mad_card_event event;
        require(header.type == MAD_FRAME_REPLY
                    ? header.length == 0
                    : mad_read_event(body, header.length, &event));
    } else if (header.message == MAD_MESSAGE_REPORT) {
        mad_card_report report;
        require(mad_read_report(body, header.length, &report));
    } else if (header.length > 0) {
        mad_state_part part;
        require(mad_read_state_part(body, header.length, &part));
    }
}

/**
 * Checks that two entries for a card are the same.
 *
 * @internal
 * Not with mad_state_card_equal(), which compares what would be sent, and so
 * misses anything that is never sent.
 *
 * @param a One of them.
 * @param b The other.
 */
static void check_same_card(const mad_state_card *a, const mad_state_card *b) {
    require(mad_bridge_id_compare(a->bridge, b->bridge) == 0);
    require(a->handle.value == b->handle.value);
    require(a->faults == b->faults && a->restarts == b->restarts);
    require(a->present == b->present && a->ready == b->ready);
    require(a->size_request == b->size_request);
    require(a->size_in_use == b->size_in_use);

    const mad_card_identity *card = &a->card;
    require(card->id == b->card.id && card->contract == b->card.contract);
    require(card->caps == b->card.caps && card->rates == b->card.rates);
    require(card->input_count == b->card.input_count);

    const mad_bridge_abilities *can = &a->abilities;
    const mad_bridge_abilities *other = &b->abilities;
    require(can->rates == other->rates && can->inputs == other->inputs);
    require(can->safe_size == other->safe_size);
    require(can->min_size == other->min_size);
    require(can->receive_frames == other->receive_frames);
    require(can->send_time_us == other->send_time_us);
    require(can->receive_time_us == other->receive_time_us);
    require(can->max_delay_us == other->max_delay_us);
    require(can->hot_plug == other->hot_plug);
    require(can->aux_power == other->aux_power);
    require(can->capacity == other->capacity);
}

/**
 * Checks that two routes are the same.
 *
 * @param a One of them.
 * @param b The other.
 */
static void check_same_route(const mad_state_route *a,
                             const mad_state_route *b) {
    require(a->dest.value == b->dest.value && a->input == b->input);
    require(a->source.value == b->source.value);
    require(a->align_group == b->align_group && a->refused == b->refused);
    require(a->delay_request_us == b->delay_request_us && a->delay == b->delay);
}

/**
 * Checks that the state a bridge holds is the same after it has been sent.
 *
 * @param bridge The bridge.
 */
static void check_state_survives(const mad_bridge *bridge) {
    const mad_state *held = mad_store_held(&bridge->store);
    if (mad_state_version_is_none(held->version)) {
        return;
    }
    mad_store *other = calloc(1, sizeof *other);
    require(other != nullptr);
    const mad_state_envelope envelope = {.from = bridge->config.id};
    bool complete = false;
    for (uint8_t i = 0; i < mad_state_part_count(held, nullptr); ++i) {
        uint8_t bytes[MAD_CONTROL_FRAME_MAX];
        const size_t size =
            mad_write_state_frame(held, nullptr, i, &envelope, bytes);
        const size_t headers =
            MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
        mad_state_part part;
        require(mad_read_state_part(bytes + headers, size - headers, &part));
        complete = mad_store_take_part(other, &part, 0);
    }
    require(complete && mad_store_finish(other));

    const mad_state *arrived = &other->next;
    require(mad_state_version_equal(arrived->version, held->version));
    require(arrived->apply_at.ns == held->apply_at.ns);
    require(arrived->host_status == held->host_status);
    require(arrived->rate == held->rate);
    require(arrived->rate_request == held->rate_request);
    require(arrived->network_time_us == held->network_time_us);
    require(arrived->on == held->on && arrived->is_new == held->is_new);
    require(arrived->is_chosen == held->is_chosen);
    require(arrived->defaults_apply == held->defaults_apply);
    require(arrived->card_count == held->card_count &&
            arrived->route_count == held->route_count);
    for (size_t i = 0; i < held->card_count; ++i) {
        check_same_card(&arrived->cards[i], &held->cards[i]);
    }
    for (size_t i = 0; i < held->route_count; ++i) {
        check_same_route(&arrived->routes[i], &held->routes[i]);
    }
    free(other);
}

/**
 * Checks and keeps a frame that a bridge has sent.
 *
 * @param network The network.
 * @param from Which bridge sent it.
 * @param frame The frame.
 */
static void send(fuzz_network *network, size_t from, const mad_frame *frame) {
    if (frame->size < MAD_ETHERNET_HEADER_SIZE ||
        frame->size > sizeof frame->bytes) {
        abort();
    }
#ifdef CHECKS_INITIALIZED
    __msan_check_mem_is_initialized(frame->bytes, frame->size);
#endif
    check_readable(frame->bytes, frame->size);
    sent_frame *last = &network->last[from];
    last->from = from;
    last->size = frame->size;
    memcpy(last->bytes, frame->bytes, frame->size);
    if (network->queued < QUEUE_SIZE) {
        network->queue[network->queued++] = *last;
    }
}

/**
 * Starts a controller card from reset.
 *
 * @param card The card.
 */
static void reset_controller(controller_card *card) {
    memset(card->registers, 0, sizeof card->registers);
    card->registers[MAD_REG_ID / 2] = 0x0C01;
    card->registers[MAD_REG_CONTRACT / 2] = MAD_VERSION_CODE(2, 0, 0);
    card->registers[MAD_REG_CAPS / 2] =
        MAD_CAP_HID | MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK;
    card->registers[MAD_REG_RATES / 2] = MAD_RATE_48000 | MAD_RATE_96000;
    card->registers[MAD_REG_INPUT_COUNT / 2] = 0x0202;
    card->registers[MAD_REG_STATUS / 2] =
        MAD_STATUS_READY | MAD_STATUS_CLOCK_LOCK;
    card->registers[MAD_REG_INT_ENABLE / 2] = MAD_INT_READY | MAD_INT_MAILBOX;
}

/**
 * Tells a bridge whether its controller card holds INT_N low.
 *
 * @param network The network.
 * @param at Which bridge.
 */
static void update_interrupt(fuzz_network *network, size_t at) {
    const uint16_t *registers = network->controllers[at].registers;
    mad_bridge_set_card_interrupt(network->bridges[at], network->now,
                                  (registers[MAD_REG_INT_FLAGS / 2] &
                                   registers[MAD_REG_INT_ENABLE / 2]) != 0);
}

/**
 * Has a controller card carry out a write.
 *
 * @param card The card.
 * @param action What to write.
 */
static void write_controller(controller_card *card,
                             const mad_card_action *action) {
    for (size_t i = 0; i < action->count; ++i) {
        const size_t at = action->address / 2 + i;
        const uint16_t value = action->values[i];
        require(at < REGISTERS);
        if (at == MAD_REG_INT_FLAGS / 2) {
            card->registers[at] &= (uint16_t)~value;
        } else {
            card->registers[at] = value;
        }
        if (at == MAD_REG_CONTROL / 2 && (value & MAD_CONTROL_SHUTDOWN) != 0) {
            card->registers[MAD_REG_STATUS / 2] |= MAD_STATUS_SHUTDOWN_OK;
        }
    }
}

/**
 * Has a card answer, or not.
 *
 * @internal
 * There is exactly as much memory as was asked for, so that AddressSanitizer
 * notices if the bridge reads more.
 *
 * @param network The network.
 * @param at Which bridge asks.
 * @param action What it asks for.
 */
static void answer(fuzz_network *network, size_t at,
                   const mad_card_action *action) {
    controller_card *card = &network->controllers[at];
    const size_t count =
        action->kind == MAD_CARD_ACTION_READ ? action->count : 0;
    const bool answered = card->is_used || (take(&network->input) & 1U) != 0;
    uint16_t *values = nullptr;
    if (answered && count > 0) {
        values = malloc(count * sizeof *values);
        if (values == nullptr) {
            abort();
        }
        for (size_t i = 0; i < count; ++i) {
            values[i] = card->is_used ? card->registers[action->address / 2 + i]
                                      : take_u16(&network->input);
        }
    } else if (card->is_used) {
        write_controller(card, action);
    }
    mad_bridge_card_done(network->bridges[at], network->now, answered, values);
    free(values);
    if (card->is_used) {
        update_interrupt(network, at);
    }
}

/**
 * The time of a bridge's audio clocks.
 *
 * @param network The network.
 * @param at Which bridge.
 * @return The time.
 */
static mad_shared_time audio_time(const fuzz_network *network, size_t at) {
    const mad_shared_time time = {network->now.ns +
                                  network->audio[at]->clock_offset};
    return time;
}

/**
 * Starts or stops a bridge's audio clocks.
 *
 * @param network The network.
 * @param at Which bridge.
 * @param action What it asks for.
 */
static void switch_clocks(fuzz_network *network, size_t at,
                          const mad_card_action *action) {
    audio_side *side = network->audio[at];
    side->rate = action->on ? action->rate : 0;
    if (action->on) {
        require(action->rate != 0);
        side->clock_offset = side->shared_offset;
        side->period = 0;
        mad_audio_restart(&side->audio, audio_time(network, at));
    }
}

/**
 * Asks a bridge's audio how its inputs have been doing, and tells the bridge.
 *
 * @param network The network.
 * @param at Which bridge.
 */
static void report_audio(fuzz_network *network, size_t at) {
    // Not cleared, so that MemorySanitizer notices what is left unset.
    mad_audio_report report;
    mad_audio_take_report(&network->audio[at]->audio, audio_time(network, at),
                          &report);
    require(report.count <= INPUTS);
    mad_bridge_audio_report(network->bridges[at], network->now, &report);
}

/**
 * Has a card do what a bridge asks of it.
 *
 * @param network The network.
 * @param at Which bridge.
 * @param action What it asks for.
 */
static void run_card(fuzz_network *network, size_t at,
                     const mad_card_action *action) {
    switch (action->kind) {
    case MAD_CARD_ACTION_READ:
    case MAD_CARD_ACTION_WRITE:
        answer(network, at, action);
        break;
    case MAD_CARD_ACTION_POWER:
    case MAD_CARD_ACTION_RESET:
        reset_controller(&network->controllers[at]);
        break;
    case MAD_CARD_ACTION_CLOCKS:
        switch_clocks(network, at, action);
        break;
    }
}

/**
 * Has a bridge do everything that it wants to do now.
 *
 * @param network The network.
 * @param at Which bridge.
 */
static void run(fuzz_network *network, size_t at) {
    for (int i = 0; i < ACTIONS_MAX; ++i) {
        // Not cleared, so that MemorySanitizer notices what is left unset.
        mad_action action;
        if (!mad_bridge_poll(network->bridges[at], network->now, &action)) {
            return;
        }
        switch (action.kind) {
        case MAD_ACTION_CARD:
            run_card(network, at, &action.card);
            break;
        case MAD_ACTION_SEND_FRAME:
            send(network, at, &action.frame);
            break;
        case MAD_ACTION_AUDIO_PLAN:
            mad_audio_set_plan(&network->audio[at]->audio,
                               audio_time(network, at), &action.plan);
            break;
        case MAD_ACTION_AUDIO_REPORT:
            report_audio(network, at);
            break;
        }
    }
    abort();
}

/**
 * Delivers a frame.
 *
 * @internal
 * It is copied to memory of exactly its size, so that AddressSanitizer
 * notices if the bridge reads past its end.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 * @param bytes The frame.
 * @param size How many bytes it has.
 */
static void deliver(fuzz_network *network, size_t to, const uint8_t *bytes,
                    size_t size) {
    uint8_t *copy = malloc(size > 0 ? size : 1);
    if (copy == nullptr) {
        abort();
    }
    if (size > 0) {
        memcpy(copy, bytes, size);
    }
    mad_bridge_receive(network->bridges[to], network->now, copy, size);
    mad_audio_receive(&network->audio[to]->audio, audio_time(network, to), copy,
                      size);
    free(copy);
    run(network, to);
}

/**
 * Delivers a frame that is made of any bytes at all.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 */
static void deliver_bytes(fuzz_network *network, size_t to) {
    size_t size = take_u16(&network->input) % (FRAME_MAX + 1);
    if (size > network->input.size) {
        size = network->input.size;
    }
    const uint8_t *bytes = network->input.data;
    network->input.data += size;
    network->input.size -= size;
    deliver(network, to, bytes, size);
}

/**
 * What goes in the headers of a frame that the fuzzer makes up.
 */
typedef struct made_up_header {
    /** The end of the sender's bridge ID. */
    uint8_t from;

    /** The protocol version. */
    uint8_t version;

    /** The kind of frame, see mad_frame_type. */
    uint8_t type;

    /** The kind of message, see mad_message. */
    uint8_t message;

    /** The result, see mad_result. */
    uint8_t result;

    /** The REQUEST_ID. */
    uint16_t request_id;

    /** Bytes in the body. */
    size_t length;
} made_up_header;

/**
 * Writes a number, highest byte first.
 *
 * @param at Where to write it.
 * @param value The number.
 */
static void put_u16(uint8_t *at, size_t value) {
    at[0] = (uint8_t)((value >> 8U) & 0xFFU);
    at[1] = (uint8_t)(value & 0xFFU);
}

/**
 * Writes the headers of a frame.
 *
 * @param frame Where to write them.
 * @param header What goes in them.
 * @return Where the body goes.
 */
static uint8_t *put_headers(uint8_t *frame, const made_up_header *header) {
    const uint8_t addresses[] = {0x03, 0x4D, 0x41, 0x44, 0, 0,
                                 0x02, 0,    0,    0,    0, header->from};
    memcpy(frame, addresses, sizeof addresses);
    put_u16(frame + sizeof addresses, MAD_ETHERTYPE);
    uint8_t *control = frame + MAD_ETHERNET_HEADER_SIZE;
    control[0] = header->version;
    control[1] = header->type;
    control[2] = header->message;
    control[3] = header->result;
    put_u16(control + 4, header->request_id);
    put_u16(control + 6, header->length);
    return control + MAD_CONTROL_HEADER_SIZE;
}

/**
 * Delivers a frame with a valid header and any body.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 */
static void deliver_message(fuzz_network *network, size_t to) {
    fuzz_input *input = &network->input;
    const mad_bridge *other = network->bridges[(to + 1) % BRIDGES];
    const mad_coordination *coordination = &network->bridges[to]->coordination;
    const uint8_t from = take(input);
    const uint8_t kind = take(input);
    const uint8_t message =
        (uint8_t)(MAD_MESSAGE_BRIDGE + ((kind >> 2U) & 0x07U));
    made_up_header header = {
        // Usually from the other bridge, as the rest is mostly ignored.
        .from = (from & 0x03U) != 0 ? other->config.id.bytes[5]
                                    : (uint8_t)(from >> 2U),
        .version = (kind & 0x80U) != 0 ? take(input) : MAD_PROTOCOL_VERSION,
        .type = (uint8_t)(MAD_FRAME_AUDIO + (kind & 0x03U)),
        .message = message,
        .result = (kind & 0x40U) != 0 ? take(input) : MAD_RESULT_SUCCESS,
        // Replies are only taken if they match what was asked.
        .request_id = message == MAD_MESSAGE_COMMAND
                          ? network->bridges[to]->commands.requests[0].id
                          : coordination->sync.request.id};
    if ((kind & 0x20U) != 0) {
        header.request_id = take_u16(input);
    }

    const size_t headers = MAD_ETHERNET_HEADER_SIZE + MAD_CONTROL_HEADER_SIZE;
    header.length = take_u16(input) % (FRAME_MAX - headers + 1);
    if (header.length > input->size) {
        header.length = input->size;
    }
    uint8_t frame[FRAME_MAX];
    uint8_t *body = put_headers(frame, &header);
    for (size_t i = 0; i < header.length; ++i) {
        body[i] = take(input);
    }
    deliver(network, to, frame, headers + header.length);
}

/**
 * Delivers a whole STATE, in parts, from the other bridge.
 *
 * @internal
 * All of its parts have to agree with each other, which the fuzzer would
 * hardly ever come up with by itself.
 *
 * @param network The network.
 * @param to Which bridge receives it, if it would take it.
 */
static void deliver_state(fuzz_network *network, size_t to) {
    fuzz_input *input = &network->input;
    if (mad_bridge_is_coordinator(network->bridges[to]) &&
        !network->bridges[to]->coordination.sync.request.active) {
        // It would ignore the state, but the other bridge may not.
        to = (to + 1) % BRIDGES;
    }
    const mad_bridge *bridge = network->bridges[to];
    const mad_bridge *other = network->bridges[(to + 1) % BRIDGES];

    const uint8_t how = take(input);
    const size_t cards = take(input) % (MAD_CARDS_MAX + 2);
    const size_t routes = take_u16(input) % (MAD_ROUTES_MAX + 2);
    const size_t settings = take(input) % 100;
    const size_t size = SYSTEM_SIZE + cards * CARD_SIZE + routes * ROUTE_SIZE +
                        settings * SETTINGS_SIZE;
    uint8_t *state = malloc(size);
    if (state == nullptr) {
        abort();
    }
    memset(state, take(input), size);
    for (size_t i = 0; i < SYSTEM_SIZE - 6; ++i) {
        state[i] = take(input);
    }
    // Sometimes the numbers don't match what follows.
    put_u16(state + 10, (how & 0x01U) != 0 ? take_u16(input) : cards);
    put_u16(state + 12, (how & 0x02U) != 0 ? take_u16(input) : routes);
    put_u16(state + 14, (how & 0x04U) != 0 ? take_u16(input) : settings);

    // Sometimes the parts are not full, or too long.
    const size_t part_size = take(input) % 4 != 0
                                 ? MAD_STATE_PART_SIZE
                                 : 100 + take_u16(input) % (PART_SIZE_MAX - 99);

    // Newer than what the bridge holds, or the same.
    const mad_state_version held = mad_store_held(&bridge->store)->version;
    const uint32_t generation = held.generation + ((how >> 3U) & 0x03U);
    const bool reply = bridge->coordination.sync.request.active;
    const size_t parts = (size + part_size - 1) / part_size;
    for (size_t part = 0; part < parts; ++part) {
        const size_t start = part * part_size;
        const size_t left = size - start;
        const size_t length = left < part_size ? left : part_size;
        const made_up_header header = {
            .from = other->config.id.bytes[5],
            .version = MAD_PROTOCOL_VERSION,
            .type = reply ? MAD_FRAME_REPLY : MAD_FRAME_REQUEST,
            .message = reply ? MAD_MESSAGE_GET_STATE : MAD_MESSAGE_STATE,
            .request_id = reply ? bridge->coordination.sync.request.id : 0,
            .length = PART_HEADER_SIZE + length};
        uint8_t frame[FRAME_MAX];
        uint8_t *body = put_headers(frame, &header);
        memset(body, 0, PART_HEADER_SIZE);
        put_u16(body, generation >> 16U);
        put_u16(body + 2, generation & 0xFFFFU);
        body[7] = (uint8_t)(how >> 5U);
        memcpy(body + 8, other->config.id.bytes, sizeof other->config.id.bytes);
        body[24] = (uint8_t)part;
        body[25] = (uint8_t)parts;
        memcpy(body + PART_HEADER_SIZE, state + start, length);
        deliver(network, to, frame,
                (size_t)(body - frame) + PART_HEADER_SIZE + length);
    }
    free(state);
    check_state_survives(bridge);
}

/**
 * Delivers proper messages from bridges that are heard this once.
 *
 * @param network The network.
 * @param to Which bridge receives them.
 */
static void deliver_strangers(fuzz_network *network, size_t to) {
    fuzz_input *input = &network->input;
    const uint8_t how = take(input);
    const unsigned count = (how & 0x01U) != 0 ? take(input) : 1;
    const uint8_t first = take(input);
    const uint32_t number = take(input);
    const mad_state_version held = {
        // Close to the lowest number or to the highest.
        .generation = (how & 0x02U) != 0 ? UINT32_MAX - number : number,
        .change = take(input),
        .coordinator = network->bridges[(how >> 2U) % BRIDGES]->config.id};

    for (unsigned i = 0; i < count; ++i) {
        const mad_sender sender = {
            .id = {{0x02, 0, 0, 0, 1, (uint8_t)(first + i)}},
            .has_card = (how & 0x08U) != 0,
            .startup_complete = (how & 0x10U) != 0,
            .state_is_new = (how & 0x20U) != 0,
            .state_is_chosen = (how & 0x80U) != 0};
        uint8_t frame[MAD_CONTROL_FRAME_MAX];
        size_t size = 0;
        if ((how & 0x40U) != 0) {
            const mad_coordinator_message message = {
                .sender = sender, .held = held, .followers = 2};
            size = mad_write_coordinator_frame(&message, frame);
        } else {
            const mad_bridge_message message = {
                .sender = sender,
                .follows = mad_follower_follows(
                    &network->bridges[to]->coordination.follower),
                .held = held,
                .faults = take(input),
                .abilities = {.capacity = take(input)}};
            size = mad_write_bridge_frame(&message, frame);
        }
        deliver(network, to, frame, size);
    }
}

/**
 * Takes the address of a register, which is usually one that can be written.
 *
 * @param input What is left of the fuzzer's choices.
 * @param is_host Whether it is a Host register, and not a card's.
 * @return The address.
 */
static uint8_t take_address(fuzz_input *input, bool is_host) {
    static const uint8_t host[] = {
        MAD_HOST_REG_RATE_REQUEST, MAD_HOST_REG_POWER_OFF,
        MAD_HOST_REG_CARD_INDEX,   MAD_HOST_REG_ROUTE_DEST,
        MAD_HOST_REG_ROUTE_APPLY,  MAD_HOST_REG_SIZE_REQUEST,
        MAD_HOST_REG_ALIGN_GROUP,  MAD_HOST_REG_POWER_ON};
    static const uint8_t card[] = {MAD_REG_CONTROL,     MAD_REG_GAIN_L,
                                   MAD_REG_MUTE,        MAD_REG_INPUT_ENABLE,
                                   MAD_REG_INT_ENABLE,  MAD_REG_INPUT_GAIN_1,
                                   MAD_REG_INPUT_PAN_1, 0x60};
    const uint8_t choice = take(input);
    if ((choice & 0x80U) != 0) {
        return take(input);
    }
    return is_host ? host[choice % sizeof host] : card[choice % sizeof card];
}

/**
 * Delivers a proper command for the bridge's own card, from the other bridge.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 */
static void deliver_command(fuzz_network *network, size_t to) {
    fuzz_input *input = &network->input;
    const mad_bridge *bridge = network->bridges[to];
    const mad_bridge *other = network->bridges[(to + 1) % BRIDGES];
    const mad_state_card *entry =
        mad_state_find_card(mad_store_held(&bridge->store), bridge->config.id);
    const uint8_t how = take(input);
    const uint16_t handle =
        entry != nullptr ? entry->handle.value : take_u16(input);
    const bool is_host = (how & 0x20U) != 0;
    mad_command command = {.target = {is_host ? MAD_HOST_HANDLE : handle},
                           .address = take_address(input, is_host),
                           .opcode = (how & 0x10U) != 0 ? MAD_OPCODE_READ
                                                        : MAD_OPCODE_WRITE,
                           .count = (uint8_t)(1 + (how & 0x0FU)),
                           .route_dest = is_host ? handle : 0,
                           .route_input = is_host ? take(input) : 0,
                           .route_source = is_host ? handle : 0};
    for (size_t i = 0; i < command.count; ++i) {
        command.values[i] = take_u16(input);
    }
    uint8_t frame[MAD_CONTROL_FRAME_MAX];
    const size_t size = mad_write_command_frame(
        &command, other->config.id, bridge->config.id, take_u16(input), frame);
    deliver(network, to, frame, size);
}

/**
 * Delivers an audio frame from the other bridge, for one of the inputs.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 */
static void deliver_audio(fuzz_network *network, size_t to) {
    fuzz_input *input = &network->input;
    const mad_audio_plan *plan = &network->audio[to]->audio.plan;
    const uint8_t how = take(input);
    const uint64_t current = mad_sample_at(audio_time(network, to), plan->rate);
    const uint8_t samples = (uint8_t)(6 * mad_rate_multiple(plan->rate));
    const mad_audio_header header = {
        .rate = (how & 0x01U) != 0 ? take_u16(input) : plan->rate,
        .format = (how & 0x02U) != 0 ? take(input) : MAD_AUDIO_FORMAT,
        .samples = (how & 0x04U) != 0 ? take(input) : samples,
        .source = plan->inputs[(how >> 7U) % INPUTS].source,
        // Around the current sample, or anywhere at all.
        .first_sample = (how & 0x08U) != 0
                            ? (uint64_t)take_u16(input) << (take(input) % 64U)
                            : current + take_u16(input) % 1024U - 512U};
    uint8_t frame[MAD_ETHERNET_HEADER_SIZE + MAD_AUDIO_HEADER_SIZE +
                  UINT8_MAX * MAD_STEREO_SIZE];
    memset(frame, take(input), sizeof frame);
    size_t size = mad_write_audio_header(
        &header, network->bridges[(to + 1) % BRIDGES]->config.id, frame);
    require(size <= sizeof frame);
    if ((how & 0x10U) != 0) {
        size = take_u16(input) % (size + 1);
    }
    deliver(network, to, frame, size);
}

/**
 * Checks that samples have been written.
 *
 * @param samples The samples.
 * @param count How many there are.
 */
static void check_written(const mad_stereo *samples, size_t count) {
#ifdef CHECKS_INITIALIZED
    __msan_check_mem_is_initialized(samples, count * sizeof *samples);
#else
    (void)samples;
    (void)count;
#endif
}

/**
 * Has a card play and send one block of samples.
 *
 * @param network The network.
 * @param at Which bridge.
 * @param count Samples in the block.
 */
static void play_block(fuzz_network *network, size_t at, size_t count) {
    audio_side *side = network->audio[at];
    const mad_shared_time time = audio_time(network, at);
    const uint64_t first = side->period;
    // Also an input that the bridge does not have.
    for (uint8_t input = 0; input <= INPUTS + 1; ++input) {
        mad_stereo samples[BLOCK_MAX];
        mad_audio_play(&side->audio, input, first, samples, count);
        check_written(samples, count);
    }
    mad_audio_played(&side->audio, time, first, count);
    side->period += count;
    network->now.ns += count * SECOND / (side->rate * UINT64_C(100));

    for (size_t i = 0; i < count; ++i) {
        const mad_stereo sample = {(int32_t)i, -1};
        const size_t size = mad_audio_capture(&side->audio, first + i, sample);
        require(size <= sizeof side->audio.frame);
        if (size > 0) {
#ifdef CHECKS_INITIALIZED
            __msan_check_mem_is_initialized(side->audio.frame, size);
#endif
            deliver(network, (at + 1) % BRIDGES, side->audio.frame, size);
        }
    }
}

/**
 * Has a card play and send for a while, if its clocks run.
 *
 * @param network The network.
 * @param at Which bridge.
 */
static void play(fuzz_network *network, size_t at) {
    const audio_side *side = network->audio[at];
    const uint8_t how = take(&network->input);
    const size_t count = 1 + take(&network->input) % BLOCK_MAX;
    for (unsigned i = 0; i <= (how & 0x0FU) && side->rate != 0; ++i) {
        const uint64_t current =
            mad_sample_at(audio_time(network, at), side->rate);
        if (side->period <= current) {
            network->audio[at]->period = current + 1 + (how >> 4U);
        }
        play_block(network, at, count);
    }
}

/**
 * Plugs in a card, or pulls it out.
 *
 * @param network The network.
 * @param at Which bridge.
 */
static void swap_card(fuzz_network *network, size_t at) {
    controller_card *card = &network->controllers[at];
    network->has_card[at] = !network->has_card[at];
    card->is_used =
        network->has_card[at] && (take(&network->input) & 0x01U) != 0;
    reset_controller(card);
    mad_bridge_set_card_interrupt(network->bridges[at], network->now, false);
    mad_bridge_set_card_present(network->bridges[at], network->now,
                                network->has_card[at]);
}

/**
 * Has a controller show a command, which may be nonsense, or raise other
 * interrupts.
 *
 * @param network The network.
 * @param at Which bridge has the controller.
 */
static void show_command(fuzz_network *network, size_t at) {
    fuzz_input *input = &network->input;
    const uint8_t how = take(input);
    uint16_t *registers = network->controllers[at].registers;
    if ((how & 0x80U) != 0) {
        registers[MAD_REG_INT_FLAGS / 2] |= take_u16(input);
        registers[MAD_REG_STATUS / 2] ^= take(input);
        update_interrupt(network, at);
        return;
    }
    const mad_state *held = mad_store_held(&network->bridges[at]->store);
    uint16_t handle = MAD_HOST_HANDLE;
    if ((how & 0x03U) == 1) {
        handle = take_u16(input);
    } else if ((how & 0x03U) > 1 && held->card_count > 0) {
        handle = held->cards[take(input) % held->card_count].handle.value;
    }
    uint16_t *mailbox = &registers[MAD_REG_MBOX_STATUS / 2];
    mailbox[0] = (how & 0x40U) != 0 ? take_u16(input) : MAD_MAILBOX_PENDING;
    mailbox[1] = handle;
    mailbox[2] = (how & 0x20U) != 0
                     ? take_u16(input)
                     : take_address(input, handle == MAD_HOST_HANDLE);
    mailbox[3] = (how & 0x10U) != 0 ? take_u16(input) : 1 + take(input) % 16;
    mailbox[4] = (how & 0x08U) != 0 ? take_u16(input) : take(input) & 0x01U;
    for (size_t i = 0; i < 16; ++i) {
        const uint8_t value = take(input);
        // A handle is often what is needed, and hard to guess.
        registers[MAD_REG_MBOX_DATA_1 / 2 + i] =
            (value & 0x80U) != 0 && held->card_count > 0
                ? held->cards[value % held->card_count].handle.value
                : value;
    }
    registers[MAD_REG_INT_FLAGS / 2] |= MAD_INT_MAILBOX;
    update_interrupt(network, at);
}

/**
 * Delivers the last frame that the other bridge sent, after damaging it.
 *
 * @param network The network.
 * @param to Which bridge receives it.
 */
static void deliver_damaged(fuzz_network *network, size_t to) {
    sent_frame frame = network->last[(to + 1) % BRIDGES];
    if (frame.size == 0) {
        return;
    }
    const uint8_t how = take(&network->input);
    for (unsigned i = 0; i < (how & 0x07U); ++i) {
        const size_t at = take_u16(&network->input) % frame.size;
        frame.bytes[at] = take(&network->input);
    }
    if ((how & 0x80U) != 0) {
        frame.size = take_u16(&network->input) % (frame.size + 1);
    }
    deliver(network, to, frame.bytes, frame.size);
}

/**
 * Tells a bridge what shared time is.
 *
 * @param network The network.
 * @param at Which bridge.
 * @param offset How far it is ahead of the bridge's own clock.
 * @param is_synced Whether it can be relied on.
 */
static void set_clock(fuzz_network *network, size_t at, uint64_t offset,
                      bool is_synced) {
    const mad_shared_time shared = {network->now.ns + offset};
    network->audio[at]->shared_offset = offset;
    mad_bridge_set_clock(network->bridges[at], network->now, shared, is_synced);
}

/**
 * Moves time on to when a bridge next has something to do.
 *
 * @param network The network.
 */
static void wait_for_work(fuzz_network *network) {
    mad_instant next = {network->now.ns + SECOND};
    for (size_t i = 0; i < BRIDGES; ++i) {
        next = mad_instant_earlier(next,
                                   mad_bridge_next_poll(network->bridges[i]));
    }
    const mad_instant soonest = {network->now.ns + US};
    network->now = next.ns > soonest.ns ? next : soonest;
}

/**
 * Runs both bridges until the next thing they do has been done, with every
 * frame delivered.
 *
 * @param network The network.
 */
static void take_step(fuzz_network *network) {
    wait_for_work(network);
    network->queued = 0;
    for (size_t i = 0; i < BRIDGES; ++i) {
        run(network, i);
    }
    // Answers are added to the queue while it is being emptied.
    for (size_t i = 0; i < network->queued; ++i) {
        const sent_frame frame = network->queue[i];
        deliver(network, (frame.from + 1) % BRIDGES, frame.bytes, frame.size);
    }
}

/**
 * Has the network work, with nothing going wrong.
 *
 * @param network The network.
 * @param duration How long, in nanoseconds.
 */
static void work_normally(fuzz_network *network, uint64_t duration) {
    const uint64_t end = network->now.ns + duration;
    for (size_t i = 0; i < BRIDGES; ++i) {
        mad_bridge_set_link(network->bridges[i], network->now, true);
    }
    while (network->now.ns < end) {
        for (size_t i = 0; i < BRIDGES; ++i) {
            set_clock(network, i, 0, true);
        }
        take_step(network);
    }
}

/**
 * Checks that the bridges agree on a coordinator and on the shared state.
 *
 * @param network The network.
 */
static void check_agreement(const fuzz_network *network) {
    const mad_bridge *a = network->bridges[0];
    const mad_bridge *b = network->bridges[1];
    require(mad_bridge_is_coordinator(a) != mad_bridge_is_coordinator(b));
    require(mad_bridge_id_compare(
                mad_follower_follows(&a->coordination.follower),
                mad_follower_follows(&b->coordination.follower)) == 0);
    require(mad_state_version_equal(mad_store_held(&a->store)->version,
                                    mad_store_held(&b->store)->version));
}

/**
 * Checks that no controller waits for a command to be completed. The contract
 * has every command end, even if it makes no sense.
 *
 * @param network The network.
 */
static void check_mailboxes(const fuzz_network *network) {
    for (size_t i = 0; i < BRIDGES; ++i) {
        const controller_card *card = &network->controllers[i];
        require(!card->is_used ||
                network->bridges[i]->card.phase != MAD_CARD_RUNNING ||
                card->registers[MAD_REG_MBOX_STATUS / 2] !=
                    MAD_MAILBOX_PENDING);
    }
}

/**
 * Has the next thing happen.
 *
 * @param network The network.
 */
static void happen(fuzz_network *network) {
    fuzz_input *input = &network->input;
    const uint8_t choice = take(input);
    const size_t at = (choice >> 7U) % BRIDGES;
    mad_bridge *bridge = network->bridges[at];
    switch ((enum event)((choice & 0x7FU) % EVENT_COUNT)) {
    case EVENT_BYTES:
        deliver_bytes(network, at);
        break;
    case EVENT_MESSAGE:
        deliver_message(network, at);
        break;
    case EVENT_STATE:
        deliver_state(network, at);
        break;
    case EVENT_STRANGERS:
        deliver_strangers(network, at);
        break;
    case EVENT_COMMAND:
        deliver_command(network, at);
        break;
    case EVENT_DAMAGED:
        deliver_damaged(network, at);
        break;
    case EVENT_TRAFFIC:
        for (unsigned steps = take(input); steps > 0; --steps) {
            take_step(network);
        }
        break;
    case EVENT_SILENCE:
        network->now.ns += take_u16(input) * (100 * US);
        break;
    case EVENT_LINK:
        mad_bridge_set_link(bridge, network->now, !bridge->link_up);
        break;
    case EVENT_CARD:
        swap_card(network, at);
        break;
    case EVENT_MAILBOX:
        if (network->controllers[at].is_used) {
            show_command(network, at);
        }
        break;
    case EVENT_AUDIO:
        deliver_audio(network, at);
        break;
    case EVENT_PLAY:
        play(network, at);
        break;
    case EVENT_CLOCK: {
        const uint8_t how = take(input);
        // Usually close to the bridge's own clock, and sometimes far off.
        const uint64_t offset = (uint64_t)take_u16(input) << (how & 0x3FU);
        set_clock(network, at, offset, (how & 0x40U) != 0);
        break;
    }
    case EVENT_COUNT:
        break;
    }
    for (size_t i = 0; i < BRIDGES; ++i) {
        run(network, i);
    }
}

/**
 * Starts one bridge, with its audio.
 *
 * @internal
 * Their memory is not cleared, so that MemorySanitizer notices what is left
 * unset.
 *
 * @param network The network.
 * @param at Which bridge.
 * @param is_power_on Whether it starts because the power came on.
 */
static void start_bridge(fuzz_network *network, size_t at, bool is_power_on) {
    network->bridges[at] = malloc(sizeof *network->bridges[at]);
    network->audio[at] = malloc(sizeof *network->audio[at]);
    if (network->bridges[at] == nullptr || network->audio[at] == nullptr) {
        abort();
    }
    const mad_bridge_config config = {
        .id = {{0x02, 0, 0, 0, 0, (uint8_t)(at + 1)}},
        .seed = at,
        .abilities = {.rates = MAD_RATE_48000 | MAD_RATE_96000,
                      .inputs = INPUTS,
                      .safe_size = 6,
                      .min_size = 1,
                      .receive_frames = 1,
                      .send_time_us = 50,
                      .receive_time_us = 50,
                      .max_delay_us = 5000,
                      .hot_plug = true,
                      .capacity = MAD_CAPACITY},
        .is_power_on = is_power_on};
    if (mad_bridge_start(network->bridges[at], sizeof *network->bridges[at],
                         network->now, &config) == nullptr) {
        abort();
    }

    audio_side *side = network->audio[at];
    side->slots = malloc(INPUTS * SLOTS * sizeof *side->slots);
    if (side->slots == nullptr) {
        abort();
    }
    side->shared_offset = 0;
    side->clock_offset = 0;
    side->rate = 0;
    side->period = 0;
    const mad_audio_config audio = {.id = config.id,
                                    .input_count = INPUTS,
                                    .slots_per_input = SLOTS,
                                    .slots = side->slots};
    mad_audio_start(&side->audio, &audio);
}

/**
 * Runs one test. libFuzzer calls it over and over.
 *
 * @param data What the fuzzer has chosen.
 * @param size How many bytes there are.
 * @return 0, as libFuzzer asks.
 */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/**
 *
 */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fuzz_network *network = calloc(1, sizeof *network);
    if (network == nullptr) {
        abort();
    }
    network->input = (fuzz_input){data, size};
    network->now.ns = SECOND;
    const uint8_t how = take(&network->input);
    for (size_t i = 0; i < BRIDGES; ++i) {
        start_bridge(network, i, ((how >> (3 + i)) & 0x01U) != 0);
        mad_bridge_set_link(network->bridges[i], network->now, true);
        if (((how >> (5 + i)) & 0x01U) != 0) {
            swap_card(network, i);
        }
    }

    if ((how & 0x01U) != 0) {
        // They meet first, and choose a coordinator.
        work_normally(network, TIME_TO_MEET);
    }
    while (network->input.size > 0) {
        happen(network);
    }
    for (size_t i = 0; i < BRIDGES; ++i) {
        check_state_survives(network->bridges[i]);
    }
    if ((how & 0x06U) == 0) {
        // Most of the time would go into this, so not every test does it.
        work_normally(network, TIME_TO_AGREE);
        check_agreement(network);
        check_mailboxes(network);
    }

    for (size_t i = 0; i < BRIDGES; ++i) {
        free(network->audio[i]->slots);
        free(network->audio[i]);
        free(network->bridges[i]);
    }
    free(network);
    return 0;
}

/** @} */
