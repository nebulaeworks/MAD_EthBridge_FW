/**
 * @file
 * PtpClock: how one bridge shares time with the others.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include "mad_bridge/types.h"

#include "mad_sim/random.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/switch.h"
#include "mad_sim/time.h"

namespace mad::sim {

/**
 * A stand-in for the Precision Time Protocol. It chooses a clock master the
 * way the real one does, and sends as many messages, but they simply hold
 * the difference between shared time and simulated time. A bridge that
 * follows a master therefore has exactly the right time. How accurate the
 * real protocol is has to be measured on hardware.
 */
class PtpClock {
  public:
    /**
     * What the clock needs from its bridge.
     */
    struct Hooks {
        /** Sends a frame. */
        std::function<void(Frame)> send;

        /** Takes the shared time, whenever the bridge follows a master or
         * is one. */
        std::function<void(mad_shared_time)> set_time;

        /** Says whether the bridge may be clock master. */
        std::function<bool()> may_be_master;
    };

    /**
     * Creates a clock that is not running.
     *
     * @param scheduler The simulated time. Must outlive the clock.
     * @param random The source of chance. Must outlive the clock.
     * @param id The bridge's ID.
     * @param hooks What the clock needs from its bridge.
     */
    PtpClock(Scheduler &scheduler, Random &random, mad_bridge_id id,
             Hooks hooks);

    /** Events refer to the clock, so it cannot be copied or moved. */
    PtpClock(const PtpClock &) = delete;

    /**
     * Events refer to the clock, so it cannot be copied or moved.
     *
     * @return Nothing.
     */
    PtpClock &operator=(const PtpClock &) = delete;

    /**
     * Starts afresh, as when the bridge is switched on.
     *
     * @param time What the clock reads to begin with.
     */
    void start(mad_shared_time time);

    /** Stops, as when the bridge is switched off. */
    void stop();

    /**
     * Takes a frame, if it is one of this clock's.
     *
     * @param frame Any frame that has arrived at the bridge.
     */
    void receive(const Frame &frame);

    /**
     * What the clock reads.
     *
     * @return The time, which is only shared if the bridge is synchronised.
     */
    [[nodiscard]] mad_shared_time now() const;

    /**
     * Whether the bridge is clock master.
     *
     * @return Whether it is.
     */
    [[nodiscard]] bool is_master() const { return is_master_; }

  private:
    /** The kinds of message. */
    enum class Message : std::uint8_t {
        /** Sent by a master, to say that it is one. */
        announce,

        /** Sent by a master, with its time. */
        sync,

        /** Sent by a bridge that follows a master. The real protocol uses
         * it to measure the cable. */
        delay_request
    };

    /**
     * A master that has been heard.
     */
    struct Master {
        /** Its bridge ID. */
        mad_bridge_id id{};

        /** When it last announced itself. */
        Time heard_at{};
    };

    /** Does whatever is due, eight times a second. */
    void tick();

    /**
     * Schedules the next tick.
     *
     * @param delay How long to wait.
     */
    void tick_after(Duration delay);

    /**
     * Sends a message.
     *
     * @param message The kind of message.
     */
    void send(Message message);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** The source of chance. */
    Random &random_;

    /** The bridge's ID. */
    mad_bridge_id id_;

    /** What the clock needs from its bridge. */
    Hooks hooks_;

    /** Shared time minus simulated time, which wraps round if negative. */
    std::uint64_t offset_{};

    /** Whether the bridge is clock master. */
    bool is_master_{};

    /** The master that the bridge follows, if any. */
    std::optional<Master> followed_;

    /** Counts ticks, since not every message is sent on each one. */
    std::uint64_t ticks_{};

    /** Rises with each start and stop, so that events from before then can
     * be recognised. */
    std::uint64_t run_{};
};

} // namespace mad::sim
