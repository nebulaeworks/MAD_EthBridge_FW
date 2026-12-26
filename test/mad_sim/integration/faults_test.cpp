/**
 * @file
 * @test
 * Whole systems in which everything that can go wrong does so at random.
 */

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_bridge/mad_bridge.h"
#include "mad_sim/mad_sim.h"

#include "desk.h"
#include "system.h"

using namespace std::chrono_literals;

namespace mad::sim::test::integration {

/**
 * @defgroup mad_sim_test_integration_faults Faults
 * @ingroup mad_sim_test_integration
 * @{
 */

namespace {

/** How many bridges there are. */
constexpr std::size_t bridge_count = 4;

/** The bridge that never restarts, so that it can remember the setup. */
constexpr std::size_t keeper = 1;

/** The card that the user has switched off. */
constexpr std::size_t disabled = 3;

/** The volume of the first card. The others have the values that follow. */
constexpr std::uint16_t first_gain = 0x0200;

/**
 * Two switches with a cable between them, two bridges on each, and a
 * controller that has made a setup.
 */
struct House : System {
    /**
     * Starts the bridges and makes the setup.
     *
     * @param seed Decides everything that is left to chance. Every other one
     * has cables that lose frames.
     */
    explicit House(std::uint64_t seed)
        : House(seed, {.lost_per_million = seed % 2 == 0 ? 0U : 10'000U}) {}

    /**
     * Starts the bridges and makes the setup.
     *
     * @param seed Decides everything that is left to chance.
     * @param link How the bridges' cables behave.
     */
    House(std::uint64_t seed, LinkConfig link)
        : System(seed, 2, link), upstairs(simulation.add_switch()),
          trunk(network, upstairs), random(seed),
          desk(*this, *nodes[0], MAD_CAP_AUDIO_SOURCE | MAD_CAP_AUDIO_SINK) {
        add(30, upstairs, link);
        add(40, upstairs, link);
        repair();
        set_up();
    }

    /** Has the user set every card, and route one to another. */
    void set_up() {
        const std::vector<std::uint16_t> handles = desk.list_cards();
        REQUIRE(handles.size() == bridge_count);
        for (std::size_t i = 0; i < bridge_count; ++i) {
            const auto gain = static_cast<std::uint16_t>(first_gain + i);
            const std::uint16_t enable = i == disabled ? 0 : 1;
            REQUIRE(desk.write(handles[i], MAD_REG_GAIN_L, {gain}) ==
                    MAD_RESULT_SUCCESS);
            REQUIRE(desk.write(handles[i], MAD_REG_CONTROL, {enable}) ==
                    MAD_RESULT_SUCCESS);
        }
        REQUIRE(desk.route(handles[2], handles[1], 2) == MAD_ROUTE_DONE);
        REQUIRE(settles(nodes, 20s));
        // Every bridge has to have heard about all of this.
        simulation.run_for(3s);
    }

    /** Checks that everything is as the user has set it. */
    void require_setup() {
        const mad_state &state = nodes[0]->state();
        REQUIRE(state.is_chosen);
        REQUIRE(state.card_count == bridge_count);
        for (std::size_t i = 0; i < bridge_count; ++i) {
            CAPTURE(i);
            const Card &card = *nodes[i]->card();
            REQUIRE(state.cards[i].ready);
            REQUIRE(card.look_at(MAD_REG_GAIN_L) == first_gain + i);
            REQUIRE(card.is_heard() == (i != disabled));
        }
        const mad_state_route *route =
            mad_state_find_route(&state, state.cards[1].handle, 2);
        REQUIRE(route != nullptr);
        REQUIRE(route->source.value == state.cards[2].handle.value);
    }

    /**
     * Lets things go wrong one after another, and then repairs everything.
     *
     * @param count How many.
     */
    void go_through(int count) {
        for (int i = 0; i < count; ++i) {
            break_something();
            simulation.run_for(random.below(Duration(3s)));
        }
        repair();
        simulation.run_for(5s);
    }

    /** Lets one thing go wrong, or puts one right. */
    void break_something() {
        const std::size_t index = random.below(std::uint64_t{bridge_count});
        Node &node = *nodes[index];
        switch (random.below(std::uint64_t{9})) {
        case 0:
            node.unplug();
            break;
        case 1:
            trunk.unplug();
            break;
        case 2:
            trunk.plug_in();
            break;
        case 3:
            restart(index);
            break;
        case 4:
            if (index != keeper) {
                node.crash();
            }
            break;
        case 5:
            node.card()->restart();
            break;
        case 6:
            if (node.bridge().card.phase >= MAD_CARD_STARTING) {
                node.card()->hang();
            }
            break;
        default:
            node.plug_in();
            break;
        }
    }

    /**
     * Cuts a bridge's power for a moment, unless it is the one that must not
     * restart.
     *
     * @param index Which bridge, from 0.
     */
    void restart(std::size_t index) {
        if (index != keeper) {
            nodes[index]->power_off();
            nodes[index]->power_on(random.below(Duration(3s)));
        }
    }

    /** Puts every cable back, and waits until this is one system. */
    void repair() {
        trunk.plug_in();
        plug_in();
        REQUIRE(starts_up(nodes, 40s));
        REQUIRE(settles(nodes, 40s));
    }

    /** The second switch. */
    Switch &upstairs;

    /** The cable between the two. */
    Trunk trunk;

    /** Decides what goes wrong. */
    Random random;

    /** The user's controller. */
    Desk desk;
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{Systems with a setup that a user has made, with many different seeds}
 * @WHEN{A few things go wrong, and are repaired}
 * @THEN{Everything is as the user has set it}
 * @END_SCENARIO
 */
TEST_CASE("A few faults do not change a chosen setup") {
    GIVEN("systems that a user has set up, with many different seeds") {
        WHEN("three things go wrong in each") {
            THEN("everything is as it was set up") {
                for (std::uint64_t seed = 0; seed < 40; ++seed) {
                    CAPTURE(seed);
                    House house(seed);
                    house.go_through(3);
                    house.require_setup();
                }
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{Systems with a setup that a user has made, with many different seeds}
 * @WHEN{One thing after another goes wrong, until everything is repaired}
 * @THEN{Some settings may be lost, but the system recovers, and the user can
 * set it up again}
 * @END_SCENARIO
 */
TEST_CASE("A system recovers from any number of faults") {
    GIVEN("systems that a user has set up, with many different seeds") {
        WHEN("thirty things go wrong in each") {
            THEN("the user can set it up again") {
                for (std::uint64_t seed = 0; seed < 20; ++seed) {
                    CAPTURE(seed);
                    House house(seed);
                    house.go_through(30);
                    house.set_up();
                    house.require_setup();
                }
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::integration
