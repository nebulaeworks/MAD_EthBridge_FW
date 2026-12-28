/**
 * @file
 * @test
 * What happens to the cards of a whole system: their settings, and when they
 * can be heard. The key tests that are mentioned are those in section 11 of the
 * transport specification.
 */

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "bridge_struct.h"
#include "mad_sim/mad_sim.h"

#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_cards Cards
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** A volume that no card starts with. */
constexpr std::uint16_t chosen_gain = 0x1234;

/** The volume that every card starts with. */
constexpr std::uint16_t first_gain = 0x7FFF;

/**
 * The left gain that a card is using.
 *
 * @param node The card's bridge.
 * @return The value of its register.
 */
std::uint16_t gain_of(const Node &node) {
    return node.card()->look_at(MAD_REG_GAIN_L);
}

/**
 * Whether a bridge knows its card's settings, and nobody has changed them.
 *
 * @param node The bridge.
 * @return Whether that is so.
 */
bool is_untouched(const Node &node) {
    const mad_card &card = node.bridge().card;
    return mad_card_knows_settings(&card) && card.own.untouched;
}

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Three bridges that work together, and a volume that has been changed}
 * @WHEN{The card's bridge restarts, or its card is swapped}
 * @THEN{The same card has its volume back before it is heard, and no other
 * card gets it}
 * @END_SCENARIO
 */
TEST_CASE("A card's settings come back after a restart") {
    GIVEN("three bridges that work together, and a changed volume") {
        System system(1, 3);
        system.plug_in();
        REQUIRE(system.starts_up(system.nodes));
        REQUIRE(system.settles(system.nodes));

        // The first bridge is the coordinator, and has to be given back its
        // settings by one that takes over from it.
        for (const std::size_t index : {std::size_t{0}, std::size_t{1}}) {
            Node &node = *system.nodes.at(index);
            WHEN("bridge " + std::to_string(index) + " restarts") {
                REQUIRE(is_untouched(node));
                node.change_setting(MAD_REG_CONTROL, MAD_CONTROL_ENABLE);
                node.change_setting(MAD_REG_GAIN_L, chosen_gain);
                system.simulation.run_for(1100ms);
                REQUIRE(node.card()->is_heard());
                REQUIRE(gain_of(node) == chosen_gain);
                node.power_off();
                system.simulation.run_for(100ms);
                node.power_on(10s);

                THEN("its card has its volume back, even if its link takes "
                     "10 s to come up") {
                    bool too_loud = false;
                    const auto waited = system.wait_until(
                        [&] {
                            const bool is_heard = node.card()->is_heard();
                            too_loud |=
                                is_heard && gain_of(node) != chosen_gain;
                            return is_heard;
                        },
                        15s);
                    REQUIRE(waited > 10s);
                    REQUIRE(waited < 13s);
                    REQUIRE_FALSE(too_loud);
                    REQUIRE_FALSE(is_untouched(node));
                }
            }

            WHEN("another card is put into bridge " + std::to_string(index) +
                 " while it is off") {
                node.change_setting(MAD_REG_GAIN_L, chosen_gain);
                system.simulation.run_for(1100ms);
                node.power_off();
                node.insert_card({.id = 0x0999});
                node.power_on();
                system.simulation.run_for(5s);

                THEN("that card is new, and keeps its own volume") {
                    REQUIRE(is_untouched(node));
                    REQUIRE(gain_of(node) == first_gain);
                }
            }
        }

        WHEN("a setting is written before the others are given back") {
            Node &node = *system.nodes[1];
            node.change_setting(MAD_REG_GAIN_L, chosen_gain);
            node.change_setting(MAD_REG_GAIN_R, chosen_gain);
            system.simulation.run_for(1100ms);
            node.power_off();
            node.power_on(1s);
            system.simulation.run_for(500ms);
            node.change_setting(MAD_REG_GAIN_L, 0x0042);
            system.simulation.run_for(3s);

            THEN("it is not overwritten") {
                REQUIRE(gain_of(node) == 0x0042);
                REQUIRE(node.card()->look_at(MAD_REG_GAIN_R) == chosen_gain);
            }
        }

        WHEN("every bridge restarts at once") {
            for (Node *node : system.nodes) {
                node->change_setting(MAD_REG_GAIN_L, chosen_gain);
            }
            system.simulation.run_for(1100ms);
            for (Node *node : system.nodes) {
                node->power_off();
            }
            for (Node *node : system.nodes) {
                node->power_on();
            }
            system.simulation.run_for(10s);

            THEN("nobody knows the settings, so every card is new") {
                for (const Node *node : system.nodes) {
                    REQUIRE(is_untouched(*node));
                    REQUIRE(gain_of(*node) == first_gain);
                }
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
