// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_AUDIO_PLAYOUT_CLOCK_H
#define MSSV_AUDIO_PLAYOUT_CLOCK_H

#include <cstdint>
#include <limits>
#include <optional>

namespace mssv {
// Logical clock for 48 kHz, 20 ms packet playback. The serialized owner
// supplies monotonic nanoseconds and reports ONLY transport-accepted packets.
// Prepared or backpressured packets do not advance song position. This is
// not a wall-clock source or a replacement for the scheduler's deadlines.
class AudioPlayoutClock final {
public:
    static constexpr std::uint64_t packet_ns = 20'000'000;
    struct Snapshot {
        std::uint64_t position_ns;
        std::uint64_t buffered_ns;
        bool running;
        std::uint64_t accepted_packets;
    };

    // Explicit track start or seek. Old remote buffer is discarded. Time
    // remains monotonic even across source changes.
    [[nodiscard]] bool start(std::uint64_t now, std::uint64_t position = 0) noexcept
    {
        if (!observe(now)) return false;
        position_ = position;
        accepted_packets_ = 0;
        remote_end_ = now;
        started_ = running_ = true;
        return true;
    }

    // Only call after a complete packet is accepted, never on a retry.
    [[nodiscard]] bool accepted(std::uint64_t now) noexcept
    {
        if (!running_ || !valid_time(now)) return false;
        const auto base = remote_end_ > now ? remote_end_ : now;
        constexpr auto max = std::numeric_limits<std::uint64_t>::max();
        if (position_ > max - packet_ns || base > max - packet_ns) return false;
        (void)observe(now);
        position_ += packet_ns;
        ++accepted_packets_;
        remote_end_ = base + packet_ns;
        return true;
    }

    // Pause freezes accepted song position, discards pending remote time,
    // and does not count the time spent paused as audio.
    [[nodiscard]] bool pause(std::uint64_t now) noexcept
    {
        if (!started_ || !observe(now)) return false;
        running_ = false;
        remote_end_ = now;
        return true;
    }

    [[nodiscard]] bool resume(std::uint64_t now) noexcept
    {
        if (!started_ || !observe(now)) return false;
        if (!running_) {
            remote_end_ = now;
            running_ = true;
        }
        return true;
    }

    [[nodiscard]] std::optional<Snapshot> snapshot(std::uint64_t now) noexcept
    {
        if (!observe(now)) return std::nullopt;
        return Snapshot{position_, running_ && remote_end_ > now ? remote_end_ - now : 0, running_, accepted_packets_};
    }

private:
    [[nodiscard]] bool valid_time(std::uint64_t now) const noexcept
    { return !seen_ || now >= last_; }

    [[nodiscard]] bool observe(std::uint64_t now) noexcept
    {
        if (!valid_time(now)) return false;
        last_ = now;
        seen_ = true;
        return true;
    }

    std::uint64_t position_ = 0, remote_end_ = 0, last_ = 0, accepted_packets_ = 0;
    bool seen_ = false, started_ = false, running_ = false;
};
} // namespace mssv
#endif
