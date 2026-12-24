/**
 * @file
 * Switch: an ordinary Ethernet switch, and the cables plugged into it.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "mad_sim/random.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/time.h"

namespace mad::sim {

/** An Ethernet frame, without its checksum. */
using Frame = std::vector<std::uint8_t>;

/** Names one port of a switch. */
enum class PortId : std::size_t {};

/**
 * How a cable behaves.
 */
struct LinkConfig {
    /** Its speed, in bits per second. */
    std::uint64_t speed{1'000'000'000};

    /** Of every million frames that cross it, how many are lost. */
    std::uint32_t lost_per_million{};
};

/**
 * How a switch behaves.
 */
struct SwitchConfig {
    /** From a frame having arrived to it being ready to leave. */
    Duration latency{std::chrono::microseconds(2)};

    /** How many bytes can wait to leave one port. Frames that do not fit
     * are dropped. */
    std::size_t queue_bytes{std::size_t{128} * 1024};
};

/**
 * What has happened to the frames so far.
 */
struct SwitchCounters {
    /** Copies that reached the far end of a cable. */
    std::uint64_t delivered{};

    /** Frames dropped because a queue was full. */
    std::uint64_t dropped{};

    /** Frames lost on a cable, by chance or because it was pulled out. */
    std::uint64_t lost{};
};

/**
 * A store-and-forward switch with one queue per port. Like an ordinary
 * unmanaged switch, it sends multicast frames to every other port, learns
 * where each address is, and sends frames for an address it does not know
 * to every other port too.
 */
class Switch {
  public:
    /** Called when a frame arrives at the device on a port. */
    using Receiver = std::function<void(const Frame &)>;

    /**
     * @param scheduler The simulated time. Must outlive the switch.
     * @param random Decides which frames are lost. Must outlive the switch.
     * @param config How the switch behaves.
     */
    Switch(Scheduler &scheduler, Random &random, SwitchConfig config = {});

    /**
     * Adds a port, with its cable unplugged.
     *
     * @param receiver Takes the frames that arrive at its device.
     * @param link How its cable behaves.
     * @return The port.
     */
    PortId add_port(Receiver receiver, LinkConfig link = {});

    /**
     * Plugs a port's cable in or out. Frames that are on a cable or in its
     * queue when it is pulled out are lost.
     *
     * @param port The port.
     * @param plugged_in Whether the cable is to be plugged in.
     */
    void set_plugged_in(PortId port, bool plugged_in);

    /**
     * Sends a frame from the device on a port.
     *
     * @param port The port.
     * @param frame The frame.
     */
    void send(PortId port, Frame frame);

    /**
     * Takes a frame that has already crossed the cable on a port. This is
     * how one switch hands a frame to another.
     *
     * @param port The port.
     * @param frame The frame.
     */
    void arrive(PortId port, const Frame &frame);

    /**
     * What has happened to the frames so far.
     *
     * @return The counters.
     */
    [[nodiscard]] const SwitchCounters &counters() const { return counters_; }

  private:
    /** An Ethernet address. */
    using Address = std::array<std::uint8_t, 6>;

    /**
     * One port and its cable.
     */
    struct Port {
        /** Takes the frames that arrive at the device. */
        Receiver receiver;

        /** How the cable behaves. */
        LinkConfig link;

        /** Whether the cable is plugged in. */
        bool plugged_in{};

        /** Rises each time the cable is pulled out, so that frames sent
         * before then can be recognised. */
        std::uint64_t unplugged_count{};

        /** When the last frame the device sent has left it. */
        Time device_free_at{};

        /** When the last frame queued towards the device has left. */
        Time queue_free_at{};
    };

    /**
     * Whether a frame is lost by chance.
     *
     * @param port The port whose cable it crosses.
     * @return Whether it is lost.
     */
    bool lost_by_chance(const Port &port);

    /**
     * Handles a frame that has arrived at the switch.
     *
     * @param from The port it arrived on.
     * @param frame The frame.
     */
    void forward(std::size_t from, const Frame &frame);

    /**
     * Queues a frame to leave through a port.
     *
     * @param to The port.
     * @param frame The frame.
     */
    void queue(std::size_t to, const Frame &frame);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** Decides which frames are lost. */
    Random &random_;

    /** How the switch behaves. */
    SwitchConfig config_;

    /** The ports, by PortId. */
    std::vector<Port> ports_;

    /** Which port each address was last seen on. */
    std::map<Address, std::size_t> learned_;

    /** What has happened to the frames so far. */
    SwitchCounters counters_;
};

/**
 * How long a frame takes to cross a cable, including the checksum, the
 * padding of short frames, and the gap that has to follow each one.
 *
 * @param frame_size Bytes in the frame, without its checksum.
 * @param speed The cable's speed, in bits per second.
 * @return The time, rounded up.
 */
Duration time_on_wire(std::size_t frame_size, std::uint64_t speed);

} // namespace mad::sim
