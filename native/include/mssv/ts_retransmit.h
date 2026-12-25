// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_RETRANSMIT_H
#define MSSV_TS_RETRANSMIT_H
#include "mssv/ts_packet.h"
#include "mssv/ts_rtt.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace mssv::ts {
// Passive readiness snapshot. When write_interest is true, register
// writable readiness instead of repeatedly polling an already-due retry.
// deadline_ms remains an independent timer (including hard expiry).
struct CommandIoSchedule {
    bool write_interest=false;
    std::optional<std::uint64_t> deadline_ms;
    void include_deadline(std::optional<std::uint64_t> value) noexcept
    {
        if(value&&(!deadline_ms||*value<*deadline_ms))deadline_ms=value;
    }
};

// Bounded single-owner retransmission storage, for already sealed wire
// datagrams. The caller authenticates ACKs before invoking acknowledge.
// The same ciphertext must be retried, never encrypted under a reused nonce.
// Separate normal/low command lanes avoid ambiguous ACK IDs.
template<std::size_t Capacity = 128>
class RetransmitQueue final {
    static_assert(Capacity > 0 && Capacity <= 256);
public:
    static constexpr std::uint64_t timeout_ms = 30000;
    static constexpr std::uint64_t retry_ms = 1000;
    enum class Insert { accepted, full, duplicate, invalid };
    enum class Action { idle, wait, resend, timeout, invalid_time };
    struct Key { Type type; std::uint16_t id; bool operator==(const Key&) const noexcept = default; };
    struct Decision {
        Action action = Action::idle;
        Key key{Type::command, 0};
        std::span<const std::uint8_t> bytes{};
        std::optional<std::uint64_t> deadline_ms;
    };
    // Fixed interval remains the default until live compatibility is proven.
    // Adaptive mode uses the connection-wide managed estimator and backoff.
    explicit RetransmitQueue(bool adaptive = false) noexcept : adaptive_(adaptive) {}
    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t current_retry_ms() const noexcept
    {
        return adaptive_ ? (rtt_.timeout_us()+999)/1000 : retry_ms;
    }
    // Register only after the initial send was accepted by transport.
    [[nodiscard]] Insert insert(Key key, std::span<const std::uint8_t> sealed,
                                std::uint64_t now_ms) noexcept
    {
        if (!valid_key(key) || sealed.empty() || sealed.size() > normal_outgoing_limit ||
            !valid_time(now_ms)) return Insert::invalid;
        if (find(key)) return Insert::duplicate;
        if (count_ == Capacity) return Insert::full;
        for (auto& s : slots_) {
            if (s.used) continue;
            s.used = true; s.key = key; s.size = sealed.size();
            std::copy(sealed.begin(), sealed.end(), s.bytes.begin());
            s.first = s.last = now_ms;
            s.retried = false;
            ++count_;
            return Insert::accepted;
        }
        return Insert::full;
    }
    [[nodiscard]] bool acknowledge(Type ack_type, std::uint16_t id) noexcept
    {
        if (ack_type != Type::ack && ack_type != Type::ack_low) return false;
        auto* s = find({ack_type == Type::ack ? Type::command : Type::command_low, id});
        if (!s) return false;
        s->used = false; s->size = 0; --count_;
        return true;
    }
    // Timestamped ACK updates RTT only when the original send was not
    // retransmitted (Karn ambiguity avoidance). Legacy ACK without a time
    // still removes the entry but cannot contribute an RTT sample.
    [[nodiscard]] bool acknowledge(Type ack_type, std::uint16_t id, std::uint64_t now_ms) noexcept
    {
        if (!valid_time(now_ms) || (ack_type != Type::ack && ack_type != Type::ack_low)) return false;
        auto* s = find({ack_type == Type::ack ? Type::command : Type::command_low, id});
        if (!s || now_ms - s->first >= timeout_ms) return false;
        if (adaptive_ && !s->retried) (void)rtt_.sample((now_ms-s->first)*1000);
        s->used=false; s->size=0; --count_;
        return true;
    }
    // Side-effect-free snapshot for an external readiness reactor.
    // Once a retry is due, writable interest replaces its retry timer,
    // but its absolute expiry must still wake the owner on backpressure.
    [[nodiscard]] CommandIoSchedule schedule(std::uint64_t now_ms) const noexcept
    {
        CommandIoSchedule out{};
        for(const auto& s:slots_){
            if(!s.used)continue;
            out.include_deadline(s.first+timeout_ms);
            const auto due=s.last+std::min(current_retry_ms(),timeout_ms-(s.last-s.first));
            if(now_ms>=due)out.write_interest=true;
            else out.include_deadline(due);
        }
        return out;
    }
    // Inspect only. A blocked send does not move its retry deadline.
    // Result span is borrowed until the next mutation of this queue.
    [[nodiscard]] Decision poll(std::uint64_t now_ms) noexcept
    {
        if (!valid_time(now_ms)) return {Action::invalid_time, {Type::command,0}, {}, std::nullopt};
        std::optional<std::uint64_t> deadline;
        for (const auto& s : slots_) {
            if (!s.used) continue;
            if (now_ms - s.first >= timeout_ms)
                return {Action::timeout, s.key, {}, s.first + timeout_ms};
        }
        for (std::size_t n = 0; n < Capacity; ++n) {
            const auto& s = slots_[(cursor_ + n) % Capacity];
            if (!s.used) continue;
            const auto due = s.last + std::min(current_retry_ms(), timeout_ms - (s.last-s.first));
            if (now_ms >= due)
                return {Action::resend, s.key, {s.bytes.data(), s.size}, due};
            if (!deadline || due < *deadline) deadline = due;
        }
        return {deadline ? Action::wait : Action::idle, {Type::command,0}, {}, deadline};
    }
    // Call only after transport accepted the retry; never on would-block.
    [[nodiscard]] bool mark_sent(Key key, std::uint64_t now_ms) noexcept
    {
        if (!valid_time(now_ms)) return false;
        auto* s = find(key);
        if (!s || now_ms - s->last < current_retry_ms() || now_ms - s->first >= timeout_ms) return false;
        s->last = now_ms;
        s->retried = true;
        if (adaptive_) rtt_.backoff();
        cursor_ = (static_cast<std::size_t>(s - slots_.data()) + 1) % Capacity;
        return true;
    }
    void reset() noexcept { slots_ = {}; count_ = cursor_ = 0; seen_ = false; last_now_ = 0; rtt_.reset(); }
private:
    struct Slot {
        bool used = false;
        bool retried = false;
        Key key{Type::command,0};
        std::array<std::uint8_t, normal_outgoing_limit> bytes{};
        std::size_t size = 0;
        std::uint64_t first = 0, last = 0;
    };
    static bool valid_key(Key k) noexcept { return k.type == Type::command || k.type == Type::command_low; }
    Slot* find(Key k) noexcept
    {
        for (auto& s : slots_) if (s.used && s.key == k) return &s;
        return nullptr;
    }
    bool valid_time(std::uint64_t now) noexcept
    {
        if ((seen_ && now < last_now_) || now > std::numeric_limits<std::uint64_t>::max() - timeout_ms)
            return false;
        seen_ = true; last_now_ = now;
        return true;
    }
    std::array<Slot,Capacity> slots_{};
    RttEstimator rtt_;
    bool adaptive_ = false;
    std::size_t count_ = 0, cursor_ = 0;
    bool seen_ = false;
    std::uint64_t last_now_ = 0;
};
} // namespace mssv::ts
#endif
