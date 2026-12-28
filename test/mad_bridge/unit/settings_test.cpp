/**
 * @file
 * @test
 * The settings of a bridge's own card.
 */

#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/inside.h"

namespace mad::bridge::test::unit {

/**
 * @defgroup mad_bridge_test_unit_settings Card settings
 * @ingroup mad_bridge_test_unit
 * @{
 */

namespace {

/** The card's ID. */
constexpr std::uint16_t card_id = 0x0042;

/**
 * Settings that all differ from each other.
 *
 * @return The settings.
 */
mad_card_settings some_settings() {
    mad_card_settings settings{};
    settings.enable = 1;
    settings.mute = 1;
    settings.input_enable = 0x0005;
    settings.gain_left = 0x1111;
    settings.gain_right = 0x2222;
    for (std::uint16_t i = 0; i < MAD_MIXER_INPUTS; ++i) {
        settings.input_gain[i] = static_cast<std::uint16_t>(0x3000 + i);
        settings.input_pan[i] = static_cast<std::uint16_t>(0x4000 + i);
    }
    return settings;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Settings that all differ}
 * @WHEN{They are looked up by register address}
 * @THEN{Each register has its own, and the rest have none}
 * @END_SCENARIO
 */
TEST_CASE("Each setting belongs to one register") {
    GIVEN("settings that all differ") {
        mad_card_settings settings = some_settings();

        WHEN("they are looked up by register address") {
            THEN("each register has its own") {
                REQUIRE(*mad_setting_at(&settings, MAD_REG_CONTROL) == 1);
                REQUIRE(*mad_setting_at(&settings, MAD_REG_GAIN_L) == 0x1111);
                REQUIRE(*mad_setting_at(&settings, MAD_REG_GAIN_R) == 0x2222);
                REQUIRE(*mad_setting_at(&settings, MAD_REG_MUTE) == 1);
                REQUIRE(*mad_setting_at(&settings, MAD_REG_INPUT_ENABLE) == 5);
                REQUIRE(*mad_setting_at(&settings, 0x22) == 0x3000);
                REQUIRE(*mad_setting_at(&settings, 0x3E) == 0x300E);
                REQUIRE(*mad_setting_at(&settings, 0x40) == 0x4000);
                REQUIRE(*mad_setting_at(&settings, 0x5C) == 0x400E);
            }

            THEN("the rest have none") {
                for (const std::uint8_t address :
                     {MAD_REG_ID, MAD_REG_STATUS, MAD_REG_RATE,
                      MAD_REG_INT_FLAGS, MAD_REG_INT_ENABLE,
                      MAD_REG_INPUT_COUNT}) {
                    CAPTURE(address);
                    REQUIRE(mad_setting_at(&settings, address) == nullptr);
                }
                REQUIRE(mad_setting_at(&settings, 0x20) == nullptr);
                REQUIRE(mad_setting_at(&settings, 0x23) == nullptr);
                REQUIRE(mad_setting_at(&settings, 0x5E) == nullptr);
                REQUIRE(mad_setting_at(&settings, 0xFE) == nullptr);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A bridge that does not know its card's settings}
 * @WHEN{They are filled in, some of them having been written in the meantime}
 * @THEN{Those that were written stay, and only a volume that somebody chose
 * counts as a change}
 * @END_SCENARIO
 */
TEST_CASE("Settings that are filled in do not undo a later change") {
    GIVEN("a bridge that does not know its card's settings") {
        mad_own_settings own{};
        const mad_card_settings values = some_settings();

        WHEN("the volume was changed before they are filled in") {
            constexpr std::array<std::uint16_t, 2> gains{0x0A0A, 0x0B0B};
            mad_own_settings_write(&own, MAD_REG_GAIN_L, gains.data(), 2);
            REQUIRE_FALSE(own.known);
            mad_own_settings_fill_in(&own, card_id, &values, true);

            THEN("the new volume stays, and the rest is filled in") {
                REQUIRE(own.known);
                REQUIRE_FALSE(own.untouched);
                REQUIRE(own.card_id == card_id);
                REQUIRE(own.values.gain_left == 0x0A0A);
                REQUIRE(own.values.gain_right == 0x0B0B);
                REQUIRE(own.values.mute == 1);
                REQUIRE(own.values.input_pan[14] == 0x400E);
            }
        }

        WHEN("only the coordinator wrote to it before they are filled in") {
            constexpr std::uint16_t inputs = 0x0002;
            mad_own_settings_write(&own, MAD_REG_INPUT_ENABLE, &inputs, 1);
            mad_own_settings_fill_in(&own, card_id, &values, true);

            THEN("they are untouched") {
                REQUIRE(own.untouched);
                REQUIRE(own.values.input_enable == 0x0002);
                REQUIRE(own.values.gain_left == 0x1111);
            }

            THEN("writing CONTROL only changes ENABLE") {
                constexpr std::uint16_t control = MAD_CONTROL_MUTE;
                mad_own_settings_write(&own, MAD_REG_CONTROL, &control, 1);
                REQUIRE(own.values.enable == 0);
                REQUIRE(own.untouched);
            }

            THEN("a change of volume, mute or mixer settings ends that") {
                for (const std::uint8_t address : {0x08, 0x0A, 0x0C, 0x40}) {
                    CAPTURE(address);
                    mad_own_settings changed = own;
                    constexpr std::uint16_t value = 0;
                    mad_own_settings_write(&changed, address, &value, 1);
                    REQUIRE_FALSE(changed.untouched);
                }
            }
        }

        WHEN("what is filled in was remembered from before") {
            mad_own_settings_fill_in(&own, card_id, &values, false);

            THEN("they are not untouched") {
                REQUIRE_FALSE(own.untouched);
                REQUIRE(own.values.enable == 1);
            }
        }
    }
}

/** @} */

} // namespace mad::bridge::test::unit
