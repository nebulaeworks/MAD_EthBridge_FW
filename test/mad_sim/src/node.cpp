#include "mad_sim/node.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "bridge_struct.h"

namespace mad::sim {

namespace {

/** One byte and its acknowledgement, at 400 kHz. */
constexpr Duration i2c_byte_time = std::chrono::nanoseconds(22'500);

/** Bridge clocks start at a random time below this. */
constexpr Duration largest_local_offset = std::chrono::hours(1);

} // namespace

/**
 *
 */
Node::Node(Scheduler &scheduler, Random &random, Switch &network,
           const NodeConfig &config)
    : scheduler_(scheduler), random_(random), network_(network),
      config_(config),
      port_(network.add_port(
          [this](const Frame &frame) {
              clock_.receive(frame);
              if (audio_) {
                  audio_->receive(frame);
              }
              if (bridge_ != nullptr) {
                  mad_bridge_receive(bridge_, local_now(), frame.data(),
                                     frame.size());
              }
              run();
          },
          config.link)),
      clock_(
          scheduler, random, config.id,
          {.send =
               [this](Frame frame) { network_.send(port_, std::move(frame)); },
           .set_time =
               [this](mad_shared_time shared) {
                   mad_bridge_set_clock(bridge_, local_now(), shared, true);
                   run();
               },
           .may_be_master =
               [this] {
                   return mad_bridge_may_be_clock_master(bridge_, local_now());
               }}) {
    if (config.has_audio) {
        audio_ = std::make_unique<AudioPort>(
            scheduler, random,
            AudioPortConfig{.id = config.id,
                            .abilities = config.abilities,
                            .speed = config.link.speed},
            AudioPort::Hooks{.send =
                                 [this](Frame frame) {
                                     if (!is_audio_broken_) {
                                         network_.send(port_, std::move(frame));
                                     }
                                 },
                             .shared_time = [this] { return clock_.now(); },
                             .card = [this] { return card_.get(); }});
    }
    start_bridge(true);
}

/**
 *
 */
void Node::plug_in() {
    plugged_in_ = true;
    if (powered_) {
        set_link(true);
    }
}

/**
 *
 */
void Node::unplug() {
    plugged_in_ = false;
    if (powered_) {
        set_link(false);
    }
}

/**
 *
 */
void Node::power_off() {
    if (!powered_) {
        return;
    }
    powered_ = false;
    ++power_cuts_;
    wake_at_.reset();
    clock_.stop();
    if (audio_) {
        audio_->reset();
    }
    network_.set_plugged_in(port_, false);
    if (card_) {
        card_->set_power(false);
        card_->set_reset(true);
    }
}

/**
 *
 */
void Node::power_on(Duration link_time) {
    if (!powered_) {
        start(true, link_time);
    }
}

/**
 *
 */
void Node::crash() {
    if (powered_) {
        power_off();
        start(false, {});
    }
}

/**
 *
 */
void Node::start(bool is_power_on, Duration link_time) {
    start_bridge(is_power_on);
    if (card_) {
        mad_bridge_set_card_present(bridge_, local_now(), true);
    }
    run();
    later(link_time, [this] {
        if (plugged_in_) {
            set_link(true);
        }
    });
}

/**
 *
 */
void Node::insert_card(const CardConfig &config) {
    remove_card();
    card_ = std::make_unique<Card>(scheduler_, config);
    // The bridge is told afterwards, as this can happen while the node carries
    // out what the bridge asked for.
    card_->on_interrupt([this] {
        if (powered_) {
            later(Duration::zero(), [this] {
                mad_bridge_set_card_interrupt(bridge_, local_now(),
                                              card_ && card_->interrupting());
                run();
            });
        }
    });
    if (powered_) {
        mad_bridge_set_card_present(bridge_, local_now(), true);
        run();
    }
}

/**
 *
 */
void Node::remove_card() {
    card_.reset();
    if (powered_) {
        mad_bridge_set_card_interrupt(bridge_, local_now(), false);
        mad_bridge_set_card_present(bridge_, local_now(), false);
        run();
    }
}

/**
 *
 */
void Node::change_setting(std::uint8_t address, std::uint16_t value) {
    mad_card_write(&bridge_->card, address, &value, 1);
    run();
}

/**
 *
 */
const mad_state &Node::state() const { return bridge_->store.current; }

/**
 *
 */
bool Node::hears(const Node &other) const {
    return mad_bridge_hears(bridge_, other.config_.id);
}

/**
 *
 */
const mad_bridge_message *Node::heard_from(const Node &other) const {
    return mad_bridge_heard_from(bridge_, other.config_.id);
}

/**
 *
 */
mad_instant Node::local_now() const {
    const auto elapsed = scheduler_.now().time_since_epoch().count();
    return {local_offset_ + static_cast<std::uint64_t>(elapsed)};
}

/**
 *
 */
void Node::start_bridge(bool is_power_on) {
    powered_ = true;
    local_offset_ =
        static_cast<std::uint64_t>(random_.below(largest_local_offset).count());
    const mad_bridge_config bridge_config{.id = config_.id,
                                          .seed = random_.next(),
                                          .abilities = config_.abilities,
                                          .firmware_version =
                                              MAD_VERSION_CODE(0, 1, 0),
                                          .is_power_on = is_power_on};
    memory_.resize((mad_bridge_size() + sizeof(std::max_align_t) - 1) /
                   sizeof(std::max_align_t));
    bridge_ = mad_bridge_start(memory_.data(),
                               memory_.size() * sizeof(std::max_align_t),
                               local_now(), &bridge_config);
    // Until it hears of another, a bridge's shared time is its own.
    clock_.start({local_now().ns});
    run();
}

/**
 *
 */
void Node::set_link(bool up) {
    network_.set_plugged_in(port_, up);
    mad_bridge_set_link(bridge_, local_now(), up);
    run();
}

/**
 * @internal
 * A wake-up that has been overtaken by an earlier one still happens. It
 * finds nothing to do, which is harmless.
 */
void Node::run() {
    mad_action action;
    while (mad_bridge_poll(bridge_, local_now(), &action)) {
        carry_out(action);
    }

    const mad_instant next = mad_bridge_next_poll(bridge_);
    if (next.ns == MAD_NEVER) {
        return;
    }
    const Time wake{Duration(static_cast<Duration::rep>(
        std::max(next.ns, local_now().ns) - local_offset_))};
    if (wake_at_ && *wake_at_ <= wake) {
        return;
    }
    wake_at_ = wake;
    later(wake - scheduler_.now(), [this, wake] {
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
    case MAD_ACTION_CARD:
        carry_out_card(action.card);
        break;
    case MAD_ACTION_SEND_FRAME:
        network_.send(port_, Frame(action.frame.bytes,
                                   action.frame.bytes + action.frame.size));
        break;
    case MAD_ACTION_AUDIO_PLAN:
        if (audio_) {
            audio_->set_plan(action.plan);
        }
        break;
    case MAD_ACTION_AUDIO_REPORT:
        if (audio_) {
            const mad_audio_report report = audio_->take_report();
            mad_bridge_audio_report(bridge_, local_now(), &report);
        }
        break;
    }
}

/**
 *
 */
void Node::carry_out_card(const mad_card_action &action) {
    switch (action.kind) {
    case MAD_CARD_ACTION_POWER:
        if (card_) {
            card_->set_reset(true);
            card_->set_clocks(false);
            card_->set_power(action.on);
        }
        if (audio_) {
            audio_->set_clocks(false, 0);
        }
        break;
    case MAD_CARD_ACTION_RESET:
        if (card_) {
            card_->set_reset(action.on);
        }
        break;
    case MAD_CARD_ACTION_CLOCKS:
        if (card_) {
            card_->set_clocks(action.on);
        }
        if (audio_) {
            audio_->set_clocks(action.on, action.rate);
        }
        break;
    case MAD_CARD_ACTION_READ:
        read_card(action.address, action.count);
        break;
    case MAD_CARD_ACTION_WRITE:
        write_card(action.address, std::span(action.values, action.count));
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
    later(bytes * i2c_byte_time, [this, values = std::move(values)] {
        mad_bridge_card_done(bridge_, local_now(), values.has_value(),
                             values ? values->data() : nullptr);
        run();
    });
}

/**
 * @internal
 * A write sends the card's address and the register address, then two bytes
 * for each register.
 */
void Node::write_card(std::uint8_t address,
                      std::span<const std::uint16_t> values) {
    const bool answered = card_ && card_->write(address, values);
    const auto bytes =
        static_cast<Duration::rep>(answered ? 2 + 2 * values.size() : 1);
    later(bytes * i2c_byte_time, [this, answered] {
        mad_bridge_card_done(bridge_, local_now(), answered, nullptr);
        run();
    });
}

/**
 *
 */
void Node::later(Duration delay, Scheduler::Event event) {
    scheduler_.after(
        delay, [this, power_cuts = power_cuts_, event = std::move(event)] {
            if (power_cuts == power_cuts_) {
                event();
            }
        });
}

} // namespace mad::sim
