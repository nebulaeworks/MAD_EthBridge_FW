#include "mad_sim/node.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace mad::sim {

namespace {

/** One byte and its acknowledgement, at 400 kHz. */
constexpr Duration i2c_byte_time = std::chrono::nanoseconds(22'500);

/** Bridge clocks start at a random time below this. */
constexpr Duration largest_clock_offset = std::chrono::hours(1);

} // namespace

/**
 *
 */
Node::Node(Scheduler &scheduler, Random &random, Switch &network,
           const NodeConfig &config)
    : scheduler_(scheduler), network_(network),
      port_(network.add_port(
          [this](const Frame &frame) {
              mad_bridge_receive(&bridge_, local_now(), frame.data(),
                                 frame.size());
              run();
          },
          config.link)),
      clock_offset_(static_cast<std::uint64_t>(
          random.below(largest_clock_offset).count())) {
    const mad_bridge_config bridge_config{
        .id = config.id, .seed = random.next(), .abilities = config.abilities};
    mad_bridge_start(&bridge_, &bridge_config);
}

/**
 *
 */
void Node::plug_in() {
    network_.set_plugged_in(port_, true);
    mad_bridge_set_link(&bridge_, local_now(), true);
    run();
}

/**
 *
 */
void Node::unplug() {
    network_.set_plugged_in(port_, false);
    mad_bridge_set_link(&bridge_, local_now(), false);
    run();
}

/**
 *
 */
void Node::insert_card(const CardConfig &config) {
    remove_card();
    card_ = std::make_unique<Card>(scheduler_, config);
    mad_bridge_set_card_present(&bridge_, local_now(), true);
    run();
}

/**
 *
 */
void Node::remove_card() {
    card_.reset();
    mad_bridge_set_card_present(&bridge_, local_now(), false);
    run();
}

/**
 *
 */
bool Node::hears(const Node &other) const {
    const mad_peer *peer =
        mad_bridge_find_peer(&bridge_, other.bridge_.config.id);
    return peer != nullptr && peer->present;
}

/**
 *
 */
const mad_bridge_message *Node::heard_from(const Node &other) const {
    const mad_peer *peer =
        mad_bridge_find_peer(&bridge_, other.bridge_.config.id);
    return peer != nullptr ? &peer->message : nullptr;
}

/**
 *
 */
mad_instant Node::local_now() const {
    const auto elapsed = scheduler_.now().time_since_epoch().count();
    return {clock_offset_ + static_cast<std::uint64_t>(elapsed)};
}

/**
 * @internal
 * A wake-up that has been overtaken by an earlier one still happens. It
 * finds nothing to do, which is harmless.
 */
void Node::run() {
    mad_action action;
    while (mad_bridge_poll(&bridge_, local_now(), &action)) {
        carry_out(action);
    }

    const mad_instant next = mad_bridge_next_poll(&bridge_);
    if (next.ns == MAD_NEVER) {
        return;
    }
    const Time wake{Duration(static_cast<Duration::rep>(
        std::max(next.ns, local_now().ns) - clock_offset_))};
    if (wake_at_ && *wake_at_ <= wake) {
        return;
    }
    wake_at_ = wake;
    scheduler_.at(wake, [this, wake] {
        if (wake_at_ == wake) {
            wake_at_.reset();
        }
        run();
    });
}

/**
 *
 */
void Node::carry_out(const mad_action &action) {
    switch (action.kind) {
    case MAD_ACTION_SEND_FRAME:
        network_.send(port_,
                      Frame(action.frame, action.frame + action.frame_size));
        break;
    case MAD_ACTION_CARD_POWER:
        if (card_) {
            card_->set_reset(true);
            card_->set_power(action.on);
        }
        break;
    case MAD_ACTION_CARD_RESET:
        if (card_) {
            card_->set_reset(action.on);
        }
        break;
    case MAD_ACTION_CARD_READ:
        read_card(action.address, action.count);
        break;
    case MAD_ACTION_CARD_WRITE:
        write_card(action.address, action.value);
        break;
    }
}

/**
 * @internal
 * A read sends the card's address, the register address and the card's
 * address again, then two bytes for each register. A card that does not
 * answer ends it after the first byte.
 */
void Node::read_card(std::uint8_t address, std::size_t count) {
    std::optional<std::vector<std::uint16_t>> values;
    if (card_) {
        values = card_->read(address, count);
    }
    const auto bytes = static_cast<Duration::rep>(values ? 3 + 2 * count : 1);
    scheduler_.after(bytes * i2c_byte_time, [this, values = std::move(values)] {
        mad_bridge_card_done(&bridge_, local_now(), values.has_value(),
                             values ? values->data() : nullptr);
        run();
    });
}

/**
 * @internal
 * A write sends the card's address, the register address and two bytes.
 */
void Node::write_card(std::uint8_t address, std::uint16_t value) {
    const bool answered = card_ && card_->write(address, std::array{value});
    scheduler_.after((answered ? 4 : 1) * i2c_byte_time, [this, answered] {
        mad_bridge_card_done(&bridge_, local_now(), answered, nullptr);
        run();
    });
}

} // namespace mad::sim
