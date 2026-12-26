/**
 * @file
 * @test
 * The shared state: how it is split into messages, and how a bridge puts
 * it back together.
 */

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_state Shared state
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** A frame, without its checksum. */
using Frame = std::vector<std::uint8_t>;

/** Bytes before a message: its Ethernet and control headers. */
constexpr std::size_t headers = 22;

/** The coordinator that made the states. */
constexpr mad_bridge_id coordinator{{0x02, 0, 0, 0, 0, 1}};

/** A bridge that asks for one. */
constexpr mad_bridge_id other{{0x02, 0, 0, 0, 0, 2}};

/**
 * A state in which every field of every entry is different.
 *
 * @param cards How many cards it lists.
 * @param routes How many routes it has.
 * @return The state.
 */
std::unique_ptr<mad_state> make_state(std::uint16_t cards,
                                      std::uint16_t routes) {
    auto state = std::make_unique<mad_state>();
    state->version = {7, 3, coordinator};
    state->apply_at = {0x0102030405060708};
    state->rate = 480;
    state->rate_request = 960;
    state->host_status = MAD_HOST_STARTUP_COMPLETE;
    state->network_time_us = 125;
    state->on = true;
    state->is_chosen = true;
    state->card_count = cards;
    state->route_count = routes;
    for (std::uint16_t i = 0; i < cards; ++i) {
        mad_state_card &card = state->cards[i];
        card.bridge = {{0x02, 0, 0, 0, 1, static_cast<std::uint8_t>(i)}};
        card.handle.value = static_cast<std::uint16_t>(0x100 + i);
        card.card = {.id = static_cast<std::uint16_t>(0x200 + i),
                     .contract = MAD_VERSION_CODE(2, 0, 0),
                     .caps = MAD_CAP_MIXER,
                     .rates = MAD_RATE_48000,
                     .input_count = 4};
        card.abilities = {.rates = MAD_RATE_96000,
                          .inputs = 15,
                          .safe_size = 6,
                          .min_size = 1,
                          .receive_frames = 2,
                          .send_time_us = 51,
                          .receive_time_us = 52,
                          .max_delay_us = 2000,
                          .hot_plug = i % 2 == 0,
                          .aux_power = i % 2 != 0,
                          .capacity = static_cast<std::uint8_t>(1 + i % 45)};
        card.faults = 1 << MAD_FAULT_NO_STREAM;
        card.restarts = static_cast<std::uint16_t>(0x300 + i);
        card.present = i % 2 == 0;
        card.ready = i % 2 != 0;
        card.size_request = 12;
        card.size_in_use = 24;
    }
    for (std::uint16_t i = 0; i < routes; ++i) {
        state->routes[i] = {.dest = {static_cast<std::uint16_t>(0x100 + i)},
                            .input = static_cast<std::uint8_t>(1 + i % 15),
                            .align_group = 9,
                            .source = {static_cast<std::uint16_t>(0x400 + i)},
                            .delay_request_us = 500,
                            .delay = static_cast<std::uint16_t>(24 + i),
                            .refused = i % 2 == 0};
    }
    return state;
}

/**
 * Writes every part of a state.
 *
 * @param state The state.
 * @param to Who asked for it, or none for a STATE message.
 * @param request_id Which request it replies to.
 * @return One frame for each part.
 */
std::vector<Frame> write_all(const mad_state &state, mad_bridge_id to = {},
                             std::uint16_t request_id = 0) {
    std::vector<Frame> frames;
    const mad_state_envelope envelope{coordinator, to, request_id};
    for (std::uint8_t part = 0; part < mad_state_part_count(&state, nullptr);
         ++part) {
        Frame frame(MAD_CONTROL_FRAME_MAX);
        frame.resize(mad_write_state_frame(&state, nullptr, part, &envelope,
                                           frame.data()));
        frames.push_back(frame);
    }
    return frames;
}

/**
 * Reads the part of a state that a frame holds.
 *
 * @param frame The frame, which has to outlive the result.
 * @return The part.
 */
mad_state_part read_part(const Frame &frame) {
    mad_state_part part{};
    REQUIRE(mad_read_state_part(frame.data() + headers, frame.size() - headers,
                                &part));
    return part;
}

/**
 * Gives a bridge's copy of the state every part of another state.
 *
 * @param store The bridge's copy.
 * @param state The state.
 * @return Whether it now holds that state.
 */
bool receive(mad_store &store, const mad_state &state) {
    bool complete = false;
    for (const Frame &frame : write_all(state)) {
        const mad_state_part part = read_part(frame);
        complete = mad_store_take_part(&store, &part, 0);
    }
    return complete && mad_store_finish(&store);
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{States of different sizes, up to the largest}
 * @WHEN{They are split into parts, and the parts arrive in reverse}
 * @THEN{No frame is too long, and the same state comes out}
 * @END_SCENARIO
 */
TEST_CASE("A state survives being split and joined") {
    GIVEN("states of different sizes") {
        struct Size {
            std::uint16_t cards;
            std::uint16_t routes;
            std::size_t parts;
        };
        for (const auto [cards, routes, parts] :
             {Size{0, 0, 1}, Size{3, 4, 1}, Size{11, 0, 1}, Size{12, 0, 2},
              Size{MAD_CARDS_MAX, MAD_ROUTES_MAX, 13}}) {
            CAPTURE(cards, routes);
            const auto state = make_state(cards, routes);

            WHEN("one with " + std::to_string(cards) + " cards is split") {
                const auto frames = write_all(*state);
                REQUIRE(frames.size() == parts);
                REQUIRE(std::ranges::all_of(frames, [](const Frame &frame) {
                    return frame.size() <= MAD_CONTROL_FRAME_MAX;
                }));

                THEN("the same state comes out of its parts") {
                    const auto store = std::make_unique<mad_store>();
                    for (std::size_t i = frames.size(); i-- > 0;) {
                        const mad_state_part part = read_part(frames[i]);
                        REQUIRE(mad_store_take_part(store.get(), &part, 0) ==
                                (i == 0));
                    }
                    REQUIRE(mad_store_finish(store.get()));
                    const mad_state *held = mad_store_held(store.get());
                    REQUIRE(held->card_count == cards);
                    REQUIRE(held->route_count == routes);
                    REQUIRE(write_all(*held) == frames);
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A state with one card and one route}
 * @WHEN{It is written}
 * @THEN{Each field is where section 8 of the specification puts it}
 * @END_SCENARIO
 */
TEST_CASE("A state is laid out as the specification says") {
    GIVEN("a state with one card and one route") {
        const auto state = make_state(1, 1);

        WHEN("it is written as a STATE message") {
            const Frame frame = write_all(*state).front();
            const std::uint8_t *body = frame.data() + headers;
            const std::uint8_t *data = body + 28;

            THEN("each field is in its place") {
                REQUIRE(frame.size() == headers + 28 + 16 + 40 + 12);
                REQUIRE(frame[0] == 0x03);
                REQUIRE(frame[15] == MAD_FRAME_REQUEST);
                REQUIRE(frame[16] == MAD_MESSAGE_STATE);
                REQUIRE(body[3] == 7);
                REQUIRE(body[7] == 3);
                REQUIRE(body[13] == 1);
                REQUIRE(body[16] == 0x01);
                REQUIRE(body[23] == 0x08);
                REQUIRE(body[24] == 0);
                REQUIRE(body[25] == 1);
                // System values.
                REQUIRE(data[1] == (480 & 0xFF));
                REQUIRE(data[5] == 1 << 5);
                REQUIRE(data[7] == 125);
                REQUIRE(data[8] == 0b1001);
                REQUIRE(data[11] == 1);
                REQUIRE(data[13] == 1);
                REQUIRE(data[15] == 0);
                // Card entry.
                REQUIRE(data[16 + 4] == 1);
                REQUIRE(data[16 + 6] == 0x01);
                REQUIRE(data[16 + 8] == 0x02);
                REQUIRE(data[16 + 33] == 1 << 5);
                REQUIRE(data[16 + 34] == 0x03);
                REQUIRE(data[16 + 36] == 0b01);
                REQUIRE(data[16 + 37] == 12);
                REQUIRE(data[16 + 38] == 24);
                // Route entry.
                REQUIRE(data[56] == 0x01);
                REQUIRE(data[56 + 2] == 1);
                REQUIRE(data[56 + 3] == 9);
                REQUIRE(data[56 + 4] == 0x04);
                REQUIRE(data[56 + 9] == 24);
                REQUIRE(data[56 + 10] == 1);
            }
        }

        WHEN("it is written as a GET_STATE reply") {
            const Frame frame = write_all(*state, other, 0x1234).front();

            THEN("it goes to the bridge that asked and names its request") {
                REQUIRE(frame[5] == 2);
                REQUIRE(frame[15] == MAD_FRAME_REPLY);
                REQUIRE(frame[16] == MAD_MESSAGE_GET_STATE);
                REQUIRE(frame[18] == 0x12);
                REQUIRE(frame[19] == 0x34);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A state with 14 cards, of which every other one has known settings}
 * @WHEN{It is written with them, and its parts are joined again}
 * @THEN{Each settings entry comes back with the handle of its card}
 * @END_SCENARIO
 */
TEST_CASE("A state can carry card settings") {
    GIVEN("a state in which every other card has known settings") {
        const auto state = make_state(14, 3);
        std::array<mad_card_settings, 14> values{};
        mad_settings_list list{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            values.at(i).enable = 1;
            values.at(i).gain_left = static_cast<std::uint16_t>(0x500 + i);
            values.at(i).input_pan[14] = static_cast<std::uint16_t>(0x600 + i);
            list.of_card[i] = i % 2 == 0 ? &values.at(i) : nullptr;
        }

        WHEN("it is written, and its parts are joined again") {
            const mad_state_envelope envelope{coordinator, other, 1};
            const std::uint8_t parts = mad_state_part_count(state.get(), &list);
            std::vector<std::uint8_t> data;
            for (std::uint8_t part = 0; part < parts; ++part) {
                Frame frame(MAD_CONTROL_FRAME_MAX);
                frame.resize(mad_write_state_frame(state.get(), &list, part,
                                                   &envelope, frame.data()));
                REQUIRE(read_part(frame).parts == parts);
                data.insert(data.end(), frame.begin() + headers + 28,
                            frame.end());
            }

            THEN("the state is the same, and seven entries follow it") {
                REQUIRE(data.size() == 16 + 14 * 40 + 3 * 12 + 7 * 72);
                REQUIRE(parts == 3);
                REQUIRE(data[15] == 7);
                const auto result = std::make_unique<mad_state>();
                REQUIRE(mad_read_state(data.data(), data.size(), result.get()));
                REQUIRE(result->card_count == 14);
            }

            THEN("each entry has its card's handle and settings") {
                mad_handle handle{};
                mad_card_settings settings{};
                for (std::size_t i = 0; i < 7; ++i) {
                    CAPTURE(i);
                    REQUIRE(mad_read_state_settings(data.data(), data.size(), i,
                                                    &handle, &settings));
                    REQUIRE(handle.value == 0x100 + 2 * i);
                    REQUIRE(settings.enable == 1);
                    REQUIRE(settings.gain_left == 0x500 + 2 * i);
                    REQUIRE(settings.input_pan[14] == 0x600 + 2 * i);
                }
                REQUIRE_FALSE(mad_read_state_settings(data.data(), data.size(),
                                                      7, &handle, &settings));
                REQUIRE_FALSE(mad_read_state_settings(
                    data.data(), data.size() - 1, 6, &handle, &settings));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{The data of a state}
 * @WHEN{Its size does not match its counts, or a count is too large}
 * @THEN{It is refused}
 * @END_SCENARIO
 */
TEST_CASE("A state that does not add up is refused") {
    GIVEN("the data of a state") {
        const auto state = make_state(1, 1);
        const Frame frame = write_all(*state).front();
        std::vector<std::uint8_t> data(frame.begin() + headers + 28,
                                       frame.end());
        const auto result = std::make_unique<mad_state>();
        REQUIRE(mad_read_state(data.data(), data.size(), result.get()));

        WHEN("its size does not match its counts") {
            THEN("it is refused") {
                REQUIRE_FALSE(mad_read_state(data.data(), 15, result.get()));
                REQUIRE_FALSE(
                    mad_read_state(data.data(), data.size() - 1, result.get()));
                data.push_back(0);
                REQUIRE_FALSE(
                    mad_read_state(data.data(), data.size(), result.get()));
            }
        }

        WHEN("it lists more cards than there is room for") {
            data.resize(16 + 40 * (MAD_CARDS_MAX + 1));
            data[11] = MAD_CARDS_MAX + 1;
            data[13] = 0;

            THEN("it is refused") {
                REQUIRE_FALSE(
                    mad_read_state(data.data(), data.size(), result.get()));
            }
        }

        WHEN("it claims to be both new and chosen") {
            data[8] = 0b1101;

            THEN("it is new") {
                REQUIRE(mad_read_state(data.data(), data.size(), result.get()));
                REQUIRE(result->is_new);
                REQUIRE_FALSE(result->is_chosen);
            }
        }

        WHEN("it has a settings entry, as GET_STATE replies can") {
            data.resize(data.size() + 72);
            data[15] = 1;

            THEN("the rest is read") {
                REQUIRE(mad_read_state(data.data(), data.size(), result.get()));
                REQUIRE(result->card_count == 1);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A state that takes two parts}
 * @WHEN{A part is not full}
 * @THEN{It is refused, unless it is the last one}
 * @END_SCENARIO
 */
TEST_CASE("Every part of a state except the last has to be full") {
    GIVEN("a state that takes two parts") {
        const auto frames = write_all(*make_state(12, 0));
        REQUIRE(frames.size() == 2);
        const auto can_read = [](const Frame &frame, std::size_t size) {
            mad_state_part part{};
            return mad_read_state_part(frame.data() + headers, size, &part);
        };

        WHEN("the first part is one byte short") {
            THEN("it is refused") {
                REQUIRE(can_read(frames[0], 28 + 458));
                REQUIRE_FALSE(can_read(frames[0], 28 + 457));
            }
        }

        WHEN("the last part is short") {
            THEN("it is read, as long as it holds something") {
                REQUIRE(can_read(frames[1], 28 + 1));
                REQUIRE_FALSE(can_read(frames[1], 28));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A state that takes several parts}
 * @WHEN{Parts are repeated, or belong to another version or request}
 * @THEN{Only parts that belong together are joined}
 * @END_SCENARIO
 */
TEST_CASE("Only parts of the same state are joined") {
    GIVEN("a state that takes two parts") {
        const auto store = std::make_unique<mad_store>();
        auto state = make_state(12, 0);
        const auto frames = write_all(*state);
        const mad_state_part first = read_part(frames[0]);
        const mad_state_part second = read_part(frames[1]);
        REQUIRE_FALSE(mad_store_take_part(store.get(), &first, 5));

        WHEN("the first part arrives twice") {
            THEN("the state is still not complete") {
                REQUIRE_FALSE(mad_store_take_part(store.get(), &first, 5));
                REQUIRE(mad_store_take_part(store.get(), &second, 5));
            }
        }

        WHEN("the second part replies to another request") {
            THEN("it starts again") {
                REQUIRE_FALSE(mad_store_take_part(store.get(), &second, 6));
                REQUIRE(mad_store_take_part(store.get(), &first, 6));
            }
        }

        WHEN("the second part is of another version") {
            ++state->version.change;
            const auto newer = write_all(*state);
            const mad_state_part newer_second = read_part(newer[1]);

            THEN("it starts again") {
                REQUIRE_FALSE(
                    mad_store_take_part(store.get(), &newer_second, 5));
                REQUIRE_FALSE(mad_store_take_part(store.get(), &second, 5));
            }
        }

        WHEN("the coordinator has restarted, and uses the same numbers again") {
            ++state->version.session;
            const auto other = write_all(*state);
            const mad_state_part other_second = read_part(other[1]);

            THEN("it starts again") {
                REQUIRE_FALSE(
                    mad_store_take_part(store.get(), &other_second, 5));
                REQUIRE_FALSE(mad_store_take_part(store.get(), &second, 5));
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that holds a state}
 * @WHEN{It receives another one}
 * @THEN{It takes it, except that a new state never replaces an established
 * one}
 * @END_SCENARIO
 */
TEST_CASE("An established state is not replaced by a new one") {
    GIVEN("a bridge that holds no state") {
        const auto store = std::make_unique<mad_store>();
        const auto established = make_state(2, 1);
        const auto fresh = make_state(1, 0);
        fresh->version = {9, 1, other};
        fresh->is_new = true;
        fresh->is_chosen = false;
        REQUIRE_FALSE(mad_store_is_established(store.get()));

        WHEN("a new state arrives and then an established one") {
            REQUIRE(receive(*store, *fresh));
            REQUIRE_FALSE(mad_store_is_established(store.get()));
            REQUIRE(receive(*store, *established));

            THEN("the established one is held") {
                REQUIRE(mad_store_is_established(store.get()));
                REQUIRE(mad_store_held(store.get())->version.generation == 7);
            }
        }

        WHEN("an established state arrives and then a new one") {
            REQUIRE(receive(*store, *established));
            REQUIRE_FALSE(receive(*store, *fresh));

            THEN("the established one is still held, and whole") {
                REQUIRE(write_all(*mad_store_held(store.get())) ==
                        write_all(*established));
            }
        }

        WHEN("a state is held but its time has not come") {
            REQUIRE(receive(*store, *established));

            THEN("it only takes effect once it is applied") {
                REQUIRE(store->current.version.generation == 0);
                mad_store_apply(store.get());
                REQUIRE(store->current.version.generation == 7);
                REQUIRE_FALSE(store->next_waiting);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
