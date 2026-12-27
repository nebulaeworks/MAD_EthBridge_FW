/**
 * @file
 * Node: one simulated bridge, with its cable and its card.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "bridge/bridge.h"
#include "state/state.h"

#include "mad_sim/audio_port.h"
#include "mad_sim/card.h"
#include "mad_sim/ptp.h"
#include "mad_sim/random.h"
#include "mad_sim/scheduler.h"
#include "mad_sim/switch.h"
#include "mad_sim/time.h"

namespace mad::sim {

/**
 * What a simulated bridge is.
 */
struct NodeConfig {
    /** Its Ethernet MAC address. */
    mad_bridge_id id{};

    /** What it can do. The defaults are the reference bridge in section 10
     * of the transport specification. */
    mad_bridge_abilities abilities{.rates = MAD_RATE_48000,
                                   .inputs = 2,
                                   .safe_size = 6,
                                   .min_size = 1,
                                   .receive_frames = 1,
                                   .send_time_us = 50,
                                   .receive_time_us = 50,
                                   .max_delay_us = 2000,
                                   .hot_plug = true,
                                   .aux_power = false,
                                   .capacity = 4};

    /** How its cable behaves. */
    LinkConfig link{};

    /** Whether audio is simulated. Leaving it out is much faster. */
    bool has_audio{};
};

/**
 * Runs the real bridge logic, and plays the part of its hardware: carries
 * out what it asks for, and tells it what happens.
 */
class Node {
  public:
    /**
     * Creates a running bridge, with its cable unplugged and no card.
     *
     * @param scheduler The simulated time. Must outlive the node.
     * @param random The source of chance. Must outlive the node.
     * @param network The switch it is cabled to. Must outlive the node.
     * @param config What the bridge is.
     */
    Node(Scheduler &scheduler, Random &random, Switch &network,
         const NodeConfig &config);

    /** Events refer to the node, so it cannot be copied or moved. */
    Node(const Node &) = delete;

    /**
     * Events refer to the node, so it cannot be copied or moved.
     *
     * @return Nothing.
     */
    Node &operator=(const Node &) = delete;

    /** Plugs in the network cable. */
    void plug_in();

    /** Pulls out the network cable. */
    void unplug();

    /** Cuts the power to the bridge, and so to its card. */
    void power_off();

    /**
     * Gives the bridge its power back. It remembers nothing.
     *
     * @param link_time How long its network link takes to come up, if the
     * cable is plugged in.
     */
    void power_on(Duration link_time = {});

    /** Restarts the bridge, as a crash would. It remembers nothing, but knows
     * that its power had not been cut. */
    void crash();

    /**
     * Plugs in a card, in place of any other.
     *
     * @param config What the card is.
     */
    void insert_card(const CardConfig &config);

    /** Pulls out the card. */
    void remove_card();

    /**
     * Changes one of the card's settings, as if a controller had done so.
     *
     * @param address The register that holds the setting.
     * @param value What to write.
     */
    void change_setting(std::uint8_t address, std::uint16_t value);

    /**
     * Breaks or repairs the part of the bridge that sends audio. The rest of it
     * works on.
     *
     * @param is_broken Whether its audio frames are lost from now on.
     */
    void break_audio(bool is_broken) { is_audio_broken_ = is_broken; }

    /**
     * The bridge's MAC address.
     *
     * @return The address.
     */
    [[nodiscard]] mad_bridge_id id() const { return config_.id; }

    /**
     * The bridge logic, to look at but not to change.
     *
     * @return The bridge.
     */
    [[nodiscard]] const mad_bridge &bridge() const { return *bridge_; }

    /**
     * The bridge's clock.
     *
     * @return The clock.
     */
    [[nodiscard]] const PtpClock &clock() const { return clock_; }

    /**
     * The shared state that is in effect on this bridge.
     *
     * @return The state. Its version is all zeros if there is none.
     */
    [[nodiscard]] const mad_state &state() const;

    /**
     * The card.
     *
     * @return The card, or nullptr if there is none.
     */
    [[nodiscard]] Card *card() { return card_.get(); }

    /**
     * The card.
     *
     * @return The card, or nullptr if there is none.
     */
    [[nodiscard]] const Card *card() const { return card_.get(); }

    /**
     * Whether this bridge can hear another one at the moment.
     *
     * @param other The other bridge.
     * @return Whether it can.
     */
    [[nodiscard]] bool hears(const Node &other) const;

    /**
     * What this bridge last heard another one say.
     *
     * @param other The other bridge.
     * @return Its last BRIDGE message, or nullptr if it has never been
     * heard.
     */
    [[nodiscard]] const mad_bridge_message *heard_from(const Node &other) const;

  private:
    /**
     * The time on the bridge's own clock. Each bridge's clock starts from a
     * different value, so that a mix-up between bridges shows.
     *
     * @return The time.
     */
    [[nodiscard]] mad_instant local_now() const;

    /**
     * Starts the bridge logic and its clock from nothing.
     *
     * @param is_power_on Whether that is because its power has been connected.
     */
    void start_bridge(bool is_power_on);

    /**
     * Starts the bridge, its card and its network link.
     *
     * @param is_power_on Whether that is because its power has been connected.
     * @param link_time How long its network link takes to come up, if the
     * cable is plugged in.
     */
    void start(bool is_power_on, Duration link_time);

    /**
     * Brings the network link up or down.
     *
     * @param up Whether it is to be up.
     */
    void set_link(bool up);

    /** Carries out everything the bridge asks for, and wakes it again when
     * it next needs it. */
    void run();

    /**
     * Carries out one action.
     *
     * @param action What to do.
     */
    void carry_out(const mad_action &action);

    /**
     * Carries out one action that is for the card.
     *
     * @param action What to do.
     */
    void carry_out_card(const mad_card_action &action);

    /**
     * Reads the card's registers, which takes as long as it would on a real
     * I2C bus.
     *
     * @param address The first register.
     * @param count How many registers.
     */
    void read_card(std::uint8_t address, std::size_t count);

    /**
     * Writes the card's registers, in the same way.
     *
     * @param address The first register.
     * @param values What to write.
     */
    void write_card(std::uint8_t address,
                    std::span<const std::uint16_t> values);

    /**
     * Schedules something, unless the bridge loses its power first.
     *
     * @param delay How long to wait.
     * @param event What to run.
     */
    void later(Duration delay, Scheduler::Event event);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** The source of chance. */
    Random &random_;

    /** The switch it is cabled to. */
    Switch &network_;

    /** What the bridge is. */
    NodeConfig config_;

    /** Its port on the switch. */
    PortId port_;

    /** The bridge's clock. */
    PtpClock clock_;

    /** Whether the network cable is plugged in. */
    bool plugged_in_{};

    /** Whether the bridge has power. */
    bool powered_{};

    /** Rises each time the bridge loses its power, so that events from
     * before then can be recognised. */
    std::uint64_t power_cuts_{};

    /** What the bridge's own clock read when the simulation started, if it
     * had been running then. */
    std::uint64_t local_offset_{};

    /** The memory of the bridge logic. */
    std::vector<std::max_align_t> memory_;

    /** The bridge logic, once it has started. */
    mad_bridge *bridge_{};

    /** The card, if there is one. */
    std::unique_ptr<Card> card_;

    /** The audio hardware, unless it is left out. */
    std::unique_ptr<AudioPort> audio_;

    /** Whether the audio frames that it sends are lost. */
    bool is_audio_broken_{};

    /** When the bridge will next be woken, if at all. */
    std::optional<Time> wake_at_;
};

} // namespace mad::sim
