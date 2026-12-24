/**
 * @file
 * @test
 * Switch: how long frames take, where they go and when they are lost.
 */

#include <chrono>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "mad_sim/mad_sim.h"

using namespace std::chrono_literals;

namespace mad::sim::test::unit {

/**
 * @defgroup mad_sim_test_unit_switch Switch
 * @ingroup mad_sim_test_unit
 * @{
 */

namespace {

/** An address that every device listens to. */
constexpr std::uint8_t to_all = 0xFF;

/**
 * A frame between two devices with addresses that end in a number.
 *
 * @param from The sender's number.
 * @param to The receiver's number, or to_all.
 * @param size How long the frame is, without its checksum.
 * @return The frame.
 */
Frame frame(std::uint8_t from, std::uint8_t to, std::size_t size = 60) {
    Frame bytes(size);
    bytes[0] = to == to_all ? 0x03 : 0x02;
    bytes[5] = to;
    bytes[6] = 0x02;
    bytes[11] = from;
    return bytes;
}

/**
 * A switch with three devices plugged in, which record when frames arrive.
 */
struct Bench {
    /** The simulated time. */
    Scheduler scheduler;

    /** Decides which frames are lost. */
    Random random{1};

    /** The switch under test. */
    Switch network;

    /** When each device received a frame. */
    std::vector<std::vector<Duration>> arrivals{3};

    /** The devices' ports. */
    std::vector<PortId> ports;

    /**
     * Plugs in the devices.
     *
     * @param link How their cables behave.
     * @param config How the switch behaves.
     */
    explicit Bench(LinkConfig link = {}, SwitchConfig config = {})
        : network(scheduler, random, config) {
        for (auto &arrived : arrivals) {
            ports.push_back(network.add_port(
                [this, &arrived](const Frame &) {
                    arrived.push_back(scheduler.now().time_since_epoch());
                },
                link));
            network.set_plugged_in(ports.back(), true);
        }
    }
};

} // namespace

/**
 * @START_SCENARIO
 * @GIVEN{The frame lengths in section 3 of the transport specification}
 * @WHEN{Their times on a gigabit cable are worked out}
 * @THEN{They give the bandwidth in its table}
 * @END_SCENARIO
 */
TEST_CASE("Time on the wire matches the bandwidth in the specification") {
    GIVEN("the frame lengths in section 3 of the specification") {
        const std::size_t size_6 = 14 + 16 + 6 * 8;
        const std::size_t size_1 = 14 + 16 + 1 * 8;

        WHEN("their times on a gigabit cable are worked out") {
            THEN("they give the bandwidth in its table") {
                // 8,000 frames a second at 6.5 Mbit/s, and 48,000 at 32.
                REQUIRE(time_on_wire(size_6, 1'000'000'000) == 816ns);
                REQUIRE(time_on_wire(size_1, 1'000'000'000) == 672ns);
                REQUIRE(time_on_wire(size_6, 100'000'000) == 8160ns);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A switch with three devices}
 * @WHEN{They send frames}
 * @THEN{Each frame goes where an ordinary switch would send it}
 * @END_SCENARIO
 */
TEST_CASE("Switch learns addresses and sends the rest everywhere") {
    GIVEN("a switch with three devices") {
        Bench bench;

        WHEN("one sends a frame to all") {
            bench.network.send(bench.ports[0], frame(0, to_all));
            bench.scheduler.run_for(1ms);

            THEN("the others get it after two cables and the switch") {
                REQUIRE(bench.arrivals[0].empty());
                REQUIRE(bench.arrivals[1] ==
                        std::vector<Duration>{672ns + 2us + 672ns});
                REQUIRE(bench.arrivals[2] == bench.arrivals[1]);
            }

            THEN("a reply goes only to the one that sent it") {
                bench.network.send(bench.ports[1], frame(1, 0));
                bench.scheduler.run_for(1ms);
                REQUIRE(bench.arrivals[0].size() == 1);
                REQUIRE(bench.arrivals[2].size() == 1);
            }
        }

        WHEN("one sends a frame to an address nobody has used") {
            bench.network.send(bench.ports[0], frame(0, 9));
            bench.scheduler.run_for(1ms);

            THEN("every other device gets it") {
                REQUIRE(bench.arrivals[1].size() == 1);
                REQUIRE(bench.arrivals[2].size() == 1);
            }
        }

        WHEN("two send to all at the same moment") {
            bench.network.send(bench.ports[0], frame(0, to_all));
            bench.network.send(bench.ports[1], frame(1, to_all));
            bench.scheduler.run_for(1ms);

            THEN("the third gets them one after the other") {
                REQUIRE(bench.arrivals[2] ==
                        std::vector<Duration>{3344ns, 3344ns + 672ns});
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A switch whose queues hold little}
 * @WHEN{Two devices send more than one port can carry}
 * @THEN{Some frames are dropped and the rest arrive}
 * @END_SCENARIO
 */
TEST_CASE("Switch drops frames when a queue is full") {
    GIVEN("a switch whose queues hold little") {
        Bench bench({}, {.queue_bytes = 3000});

        WHEN("two devices send more than one port can carry") {
            for (int i = 0; i < 10; ++i) {
                bench.network.send(bench.ports[0], frame(0, to_all, 1000));
                bench.network.send(bench.ports[1], frame(1, to_all, 1000));
            }
            bench.scheduler.run_for(1ms);

            THEN("some are dropped and the rest arrive") {
                REQUIRE(bench.arrivals[2].size() < 20);
                REQUIRE(bench.arrivals[2].size() +
                            bench.network.counters().dropped ==
                        20);
            }
        }
    }
}

/**
 * @START_SCENARIO
 * @GIVEN{A cable}
 * @WHEN{It is pulled out, or loses frames by chance}
 * @THEN{Frames on it are lost, and counted}
 * @END_SCENARIO
 */
TEST_CASE("Frames are lost on bad cables and pulled ones") {
    GIVEN("a cable that is pulled out while a frame is on it") {
        Bench bench;
        bench.network.send(bench.ports[0], frame(0, to_all));
        bench.scheduler.run_for(100ns);
        bench.network.set_plugged_in(bench.ports[0], false);

        WHEN("it is plugged back in before the frame would have arrived") {
            bench.network.set_plugged_in(bench.ports[0], true);
            bench.scheduler.run_for(1ms);

            THEN("the frame is still lost") {
                REQUIRE(bench.arrivals[1].empty());
                REQUIRE(bench.network.counters().lost == 1);
            }
        }
    }

    GIVEN("cables that lose one frame in ten") {
        Bench bench({.lost_per_million = 100'000});

        WHEN("many frames are sent") {
            for (int i = 0; i < 10'000; ++i) {
                bench.network.send(bench.ports[0], frame(0, to_all));
                bench.scheduler.run_for(10us);
            }

            THEN("about 81% cross both cables") {
                REQUIRE(bench.arrivals[1].size() > 7'900);
                REQUIRE(bench.arrivals[1].size() < 8'300);
            }
        }
    }
}

/** @} */

} // namespace mad::sim::test::unit
