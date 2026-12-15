// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_AUDIO_PACKET_SCHEDULER_H
#define MSSV_AUDIO_PACKET_SCHEDULER_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace mssv {
// Experimental, externally serialized scheduling core for one stream.
// Each packet represents exactly 20 ms of 48 kHz audio. The caller supplies
// monotonic nanoseconds (steady_clock on the host) from one time domain.
// No I/O, sleeping, worker threads or heap allocation. A future event loop
// waits on input/control notifications or the returned absolute deadline.
class AudioPacketScheduler final {
public:
    static constexpr std::size_t packet_capacity = 1275;
    static constexpr std::size_t queue_capacity = 4;
    static constexpr std::uint64_t period_ns = 20'000'000;
    static constexpr std::uint64_t late_rebase_ns = period_ns / 2;

    struct Packet {
        std::array<std::uint8_t, packet_capacity> bytes{};
        std::size_t size = 0;
    };
    enum class Push { accepted, full, invalid };
    enum class Action { paused, wait_input, wait_deadline, packet, invalid_time };
    struct Poll {
        Action action;
        // Valid for wait_deadline and packet only.
        std::uint64_t deadline_ns = 0;
        bool underrun = false;
        bool rebased = false;
    };

    [[nodiscard]] std::size_t queued() const noexcept { return count_; }
    [[nodiscard]] bool paused() const noexcept { return paused_; }

    // Reject oversized/empty packets. A full queue is backpressure, not
    // permission to drop audio; caller retains and retries the same packet.
    [[nodiscard]] Push push(std::span<const std::uint8_t> bytes) noexcept
    {
        if (bytes.empty() || bytes.size() > packet_capacity) return Push::invalid;
        if (count_ == queue_capacity) return Push::full;
        auto& slot = queue_[(head_ + count_) % queue_capacity];
        std::copy(bytes.begin(), bytes.end(), slot.bytes.begin());
        slot.size = bytes.size();
        ++count_;
        return Push::accepted;
    }

    // Pause retains queued packets but discards the old wall-clock schedule.
    // Resume starts a fresh schedule when the first queued packet is polled.
    void pause() noexcept { paused_ = true; armed_ = false; }
    void resume() noexcept
    {
        if (paused_) { paused_ = false; armed_ = false; }
    }

    // Seek/source replacement must also reset the upstream PCM/Opus state.
    // Keep the pause state, but prevent old packets/deadlines from escaping.
    void discontinuity() noexcept { head_ = 0; count_ = 0; armed_ = false; }
    void stop() noexcept { discontinuity(); pause(); }

    // Only a packet action populates output.size. The caller sends that
    // packet exactly once; a transport failure is handled by the caller.
    // A minor late wake preserves the absolute timeline; lateness of 10 ms
    // or more rebases it so there is no immediate catch-up burst.
    [[nodiscard]] Poll poll(std::uint64_t now_ns, Packet& output) noexcept
    {
        output.size = 0;
        if ((seen_time_ && now_ns < last_now_) ||
            now_ns > std::numeric_limits<std::uint64_t>::max() - period_ns)
            return {Action::invalid_time};
        seen_time_ = true;
        last_now_ = now_ns;
        if (paused_) return {Action::paused};

        if (armed_ && now_ns < next_ns_) return {Action::wait_deadline, next_ns_};
        if (count_ == 0) {
            const bool underrun = armed_;
            armed_ = false;
            return {Action::wait_input, 0, underrun};
        }

        const bool rebased = armed_ && now_ns - next_ns_ >= late_rebase_ns;
        const auto base = !armed_ || rebased ? now_ns : next_ns_;
        next_ns_ = base + period_ns;
        armed_ = true;
        const auto& slot = queue_[head_];
        std::copy_n(slot.bytes.begin(), slot.size, output.bytes.begin());
        output.size = slot.size;
        head_ = (head_ + 1) % queue_capacity;
        --count_;
        return {Action::packet, next_ns_, false, rebased};
    }

private:
    std::array<Packet, queue_capacity> queue_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    std::uint64_t last_now_ = 0;
    std::uint64_t next_ns_ = 0;
    bool paused_ = true;
    bool armed_ = false;
    bool seen_time_ = false;
};
} // namespace mssv
#endif
