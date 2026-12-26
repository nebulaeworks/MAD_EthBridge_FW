#include "mad_sim/switch.h"

#include <algorithm>
#include <utility>

namespace mad::sim {

/**
 *
 */
Duration time_on_wire(std::size_t frame_size, std::uint64_t speed) {
    constexpr std::size_t checksum = 4;
    constexpr std::size_t shortest = 64;
    constexpr std::size_t preamble_and_gap = 20;
    const std::uint64_t bits =
        8 * (std::max(frame_size + checksum, shortest) + preamble_and_gap);
    constexpr std::uint64_t ns_per_second = 1'000'000'000;
    return Duration(
        static_cast<Duration::rep>((bits * ns_per_second + speed - 1) / speed));
}

/**
 *
 */
Switch::Switch(Scheduler &scheduler, Random &random, SwitchConfig config)
    : scheduler_(scheduler), random_(random), config_(config) {}

/**
 *
 */
PortId Switch::add_port(Receiver receiver, LinkConfig link) {
    Port port;
    port.receiver = std::move(receiver);
    port.link = link;
    ports_.push_back(std::move(port));
    return PortId{ports_.size() - 1};
}

/**
 *
 */
void Switch::set_plugged_in(PortId port, bool plugged_in) {
    const auto index = std::to_underlying(port);
    Port &changed = ports_.at(index);
    if (changed.plugged_in == plugged_in) {
        return;
    }
    changed.plugged_in = plugged_in;
    if (!plugged_in) {
        ++changed.unplugged_count;
        changed.device_free_at = scheduler_.now();
        changed.queue_free_at = scheduler_.now();
        std::erase_if(learned_,
                      [&](const auto &entry) { return entry.second == index; });
    }
}

/**
 *
 */
void Switch::send(PortId port, Frame frame) {
    const auto from = std::to_underlying(port);
    Port &sender = ports_.at(from);
    if (!sender.plugged_in) {
        ++counters_.lost;
        return;
    }
    sender.device_free_at = std::max(sender.device_free_at, scheduler_.now()) +
                            time_on_wire(frame.size(), sender.link.speed);
    scheduler_.at(sender.device_free_at, [this, from,
                                          sent_before = sender.unplugged_count,
                                          frame = std::move(frame)] {
        const Port &origin = ports_[from];
        if (origin.unplugged_count != sent_before || lost_by_chance(origin)) {
            ++counters_.lost;
            return;
        }
        forward(from, frame);
    });
}

/**
 *
 */
void Switch::arrive(PortId port, const Frame &frame) {
    forward(std::to_underlying(port), frame);
}

/**
 *
 */
bool Switch::lost_by_chance(const Port &port) {
    return port.link.lost_per_million != 0 &&
           random_.below(std::uint64_t{1'000'000}) < port.link.lost_per_million;
}

/**
 *
 */
void Switch::forward(std::size_t from, const Frame &frame) {
    if (frame.size() < 12) {
        return;
    }
    Address destination;
    Address source;
    std::copy_n(frame.begin(), 6, destination.begin());
    std::copy_n(frame.begin() + 6, 6, source.begin());
    learned_[source] = from;

    // Multicast addresses have the lowest bit of their first byte set. They
    // are never a source, so they are never learned.
    if (const auto known = learned_.find(destination);
        known != learned_.end()) {
        if (known->second != from) {
            queue(known->second, frame);
        }
        return;
    }
    for (std::size_t to = 0; to < ports_.size(); ++to) {
        if (to != from) {
            queue(to, frame);
        }
    }
}

/**
 * @internal
 * How much is waiting is worked out from how long the port will be busy, so
 * the queue itself never has to be stored.
 */
void Switch::queue(std::size_t to, const Frame &frame) {
    Port &port = ports_[to];
    if (!port.plugged_in) {
        return;
    }
    const Time ready = scheduler_.now() + config_.latency;
    const Time starts = std::max(port.queue_free_at, ready);
    const auto waiting_ns =
        static_cast<std::uint64_t>((starts - ready).count());
    const std::uint64_t waiting_bytes =
        waiting_ns * (port.link.speed / 1'000'000) / 8'000;
    if (waiting_bytes + frame.size() > config_.queue_bytes) {
        ++counters_.dropped;
        return;
    }
    port.queue_free_at = starts + time_on_wire(frame.size(), port.link.speed);
    scheduler_.at(port.queue_free_at,
                  [this, to, sent_before = port.unplugged_count, frame] {
                      const Port &target = ports_[to];
                      if (target.unplugged_count != sent_before ||
                          lost_by_chance(target)) {
                          ++counters_.lost;
                          return;
                      }
                      ++counters_.delivered;
                      target.receiver(frame);
                  });
}

} // namespace mad::sim
