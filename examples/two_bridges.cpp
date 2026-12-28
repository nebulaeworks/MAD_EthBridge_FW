/**
 * @file
 * Runs two simulated bridges with a card each, and prints what each one
 * hears of the other, and which of them is the coordinator.
 */

#include <charconv>
#include <chrono>
#include <cstdint>
#include <print>
#include <span>
#include <string_view>

#include "mad_sim/mad_sim.h"

namespace {

/**
 * Prints what one bridge knows about another.
 *
 * @param name What to call the bridge that listens.
 * @param listener The bridge that listens.
 * @param other The other bridge.
 */
void print_view(std::string_view name, const mad::sim::Node &listener,
                const mad::sim::Node &other) {
    const mad_bridge_message *message = listener.heard_from(other);
    if (message == nullptr) {
        std::println("  {}: has never heard the other bridge", name);
        return;
    }
    std::println(
        "  {}: other bridge {}, card ID {:#06x}, {}", name,
        listener.hears(other) ? "present" : "missing", message->card.id,
        (message->status & MAD_STATUS_READY) != 0 ? "READY" : "not READY");

    const mad_bridge_view view = mad_bridge_get_view(&listener.bridge());
    const mad_state &state = listener.state();
    std::println(
        "            {}, state {}.{} with {} cards, startup {}{}",
        view.is_coordinator                   ? "coordinator"
        : mad_bridge_id_is_none(view.follows) ? "no coordinator"
                                              : "follows the other bridge",
        state.version.generation, state.version.change, state.card_count,
        (state.host_status & MAD_HOST_STARTUP_COMPLETE) != 0 ? "complete"
                                                             : "not complete",
        view.is_cut_off ? ", cut off" : "");
}

} // namespace

/**
 * Runs the simulation.
 *
 * @param argc How many arguments there are, including the program's name.
 * @param argv The program's name, then optionally a seed.
 * @return 0, or 1 if the seed is not a number.
 */
int main(int argc, char **argv) {
    using namespace std::chrono_literals;

    const std::span arguments(argv, static_cast<std::size_t>(argc));
    std::uint64_t seed = 1;
    if (arguments.size() > 1) {
        const std::string_view text = arguments[1];
        const auto result =
            std::from_chars(text.data(), text.data() + text.size(), seed);
        if (result.ec != std::errc{} ||
            result.ptr != text.data() + text.size()) {
            std::println(stderr, "usage: two_bridges [seed]");
            return 1;
        }
    }

    mad::sim::Simulation simulation(seed);
    auto &first =
        simulation.add_bridge({.id = mad::sim::numbered_bridge_id(1)});
    auto &second =
        simulation.add_bridge({.id = mad::sim::numbered_bridge_id(2)});
    first.insert_card({.id = 0x0101, .caps = MAD_CAP_AUDIO_SOURCE});
    second.insert_card({.id = 0x0202, .caps = MAD_CAP_AUDIO_SINK});

    const auto report = [&](std::string_view what) {
        const std::chrono::duration<double> elapsed =
            simulation.now().time_since_epoch();
        std::println("{:5.1f} s: {}", elapsed.count(), what);
        print_view("bridge 1", first, second);
        print_view("bridge 2", second, first);
    };

    std::println("seed {}", seed);
    first.plug_in();
    second.plug_in();
    simulation.run_for(100ms);
    report("cables just plugged in");
    simulation.run_for(4900ms);
    report("started up");
    second.unplug();
    simulation.run_for(4s);
    report("bridge 2 unplugged for 4 s");
    second.plug_in();
    simulation.run_for(1s);
    report("bridge 2 plugged back in");
    return 0;
}
