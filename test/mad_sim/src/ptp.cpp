#include "mad_sim/ptp.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace mad::sim {

namespace {

/** Time between Sync messages, and between delay requests. */
constexpr Duration tick_interval = std::chrono::milliseconds(125);

/** Each tick comes up to this much early, so that clock messages do not
 * keep a fixed position relative to audio. */
constexpr Duration tick_jitter = std::chrono::milliseconds(5);

/** A master announces itself on one tick out of this many. */
constexpr std::uint64_t ticks_per_announce = 2;

/** A master is lost once it has missed three announcements. */
constexpr Duration announce_timeout = std::chrono::milliseconds(760);

/** The address that PTP messages are sent to, then a place for the sender,
 * then their EtherType. */
constexpr std::array<std::uint8_t, 14> ethernet_header{
    0x01, 0x1B, 0x19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x88, 0xF7};

/** Bytes in every message, about as long as the real ones. */
constexpr std::size_t frame_size = 78;

/** Where the kind of message is. */
constexpr std::size_t at_kind = 14;

/** Where the 8 bytes of the sender's offset start. */
constexpr std::size_t at_offset = 15;

/**
 * Simulated time as a plain number.
 *
 * @param time The time.
 * @return Nanoseconds since the simulation began.
 */
std::uint64_t count(Time time) {
    return static_cast<std::uint64_t>(time.time_since_epoch().count());
}

} // namespace

/**
 *
 */
PtpClock::PtpClock(Scheduler &scheduler, Random &random, mad_bridge_id id,
                   Hooks hooks)
    : scheduler_(scheduler), random_(random), id_(id),
      hooks_(std::move(hooks)) {}

/**
 *
 */
void PtpClock::start(mad_shared_time time) {
    stop();
    offset_ = time.ns - count(scheduler_.now());
    tick_after(random_.below(tick_interval));
}

/**
 *
 */
void PtpClock::stop() {
    ++run_;
    is_master_ = false;
    followed_.reset();
}

/**
 * @internal
 * A master that hears a better one steps down at once, so that there is
 * never a moment when it takes its time from the other and still sends its
 * own.
 */
void PtpClock::receive(const Frame &frame) {
    if (frame.size() != frame_size || frame[12] != ethernet_header[12] ||
        frame[13] != ethernet_header[13]) {
        return;
    }
    mad_bridge_id sender;
    std::copy_n(frame.begin() + 6, MAD_BRIDGE_ID_SIZE, sender.bytes);

    if (frame[at_kind] == std::to_underlying(Message::announce)) {
        const bool beats_own =
            !is_master_ || mad_bridge_id_compare(sender, id_) < 0;
        const bool beats_followed =
            !followed_ || mad_bridge_id_compare(sender, followed_->id) <= 0;
        if (beats_own && beats_followed) {
            is_master_ = false;
            followed_ = {.id = sender, .heard_at = scheduler_.now()};
        }
    } else if (frame[at_kind] == std::to_underlying(Message::sync) &&
               followed_ && mad_bridge_id_compare(sender, followed_->id) == 0) {
        offset_ = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            offset_ = offset_ << 8 | frame[at_offset + i];
        }
        hooks_.set_time(now());
    }
}

/**
 *
 */
mad_shared_time PtpClock::now() const {
    return {count(scheduler_.now()) + offset_};
}

/**
 *
 */
void PtpClock::tick() {
    if (followed_ &&
        scheduler_.now() - followed_->heard_at >= announce_timeout) {
        followed_.reset();
    }
    is_master_ = hooks_.may_be_master() &&
                 (!followed_ || mad_bridge_id_compare(id_, followed_->id) < 0);
    if (is_master_) {
        followed_.reset();
        hooks_.set_time(now());
        if (ticks_ % ticks_per_announce == 0) {
            send(Message::announce);
        }
        send(Message::sync);
    } else if (followed_) {
        send(Message::delay_request);
    }
    ++ticks_;
    tick_after(tick_interval - random_.below(tick_jitter));
}

/**
 *
 */
void PtpClock::tick_after(Duration delay) {
    scheduler_.after(delay, [this, run = run_] {
        if (run == run_) {
            tick();
        }
    });
}

/**
 *
 */
void PtpClock::send(Message message) {
    Frame frame(frame_size);
    std::ranges::copy(ethernet_header, frame.begin());
    std::ranges::copy(id_.bytes, frame.begin() + 6);
    frame[at_kind] = std::to_underlying(message);
    for (std::size_t i = 0; i < 8; ++i) {
        frame[at_offset + i] =
            static_cast<std::uint8_t>(offset_ >> (56 - 8 * i) & 0xFF);
    }
    hooks_.send(std::move(frame));
}

} // namespace mad::sim
