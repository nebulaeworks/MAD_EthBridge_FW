/**
 * @file
 * Node: one simulated bridge, with its cable and its card.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "mad_bridge/bridge.h"

#include "mad_sim/card.h"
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
                                   .aux_power = false};

    /** How its cable behaves. */
    LinkConfig link{};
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

    /**
     * Plugs in a card, in place of any other.
     *
     * @param config What the card is.
     */
    void insert_card(const CardConfig &config);

    /** Pulls out the card. */
    void remove_card();

    /**
     * The bridge logic, to look at but not to change.
     *
     * @return The bridge.
     */
    [[nodiscard]] const mad_bridge &bridge() const { return bridge_; }

    /**
     * The card.
     *
     * @return The card, or nullptr if there is none.
     */
    [[nodiscard]] Card *card() { return card_.get(); }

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
     * Reads the card's registers, which takes as long as it would on a real
     * I2C bus.
     *
     * @param address The first register.
     * @param count How many registers.
     */
    void read_card(std::uint8_t address, std::size_t count);

    /**
     * Writes one of the card's registers, in the same way.
     *
     * @param address The register.
     * @param value What to write.
     */
    void write_card(std::uint8_t address, std::uint16_t value);

    /** The simulated time. */
    Scheduler &scheduler_;

    /** The switch it is cabled to. */
    Switch &network_;

    /** Its port on the switch. */
    PortId port_;

    /** What the bridge's own clock reads when the simulation starts. */
    std::uint64_t clock_offset_;

    /** The bridge logic. */
    mad_bridge bridge_{};

    /** The card, if there is one. */
    std::unique_ptr<Card> card_;

    /** When the bridge will next be woken, if at all. */
    std::optional<Time> wake_at_;
};

} // namespace mad::sim
