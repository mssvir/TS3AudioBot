// Licensed under the Open Software License v. 3.0.
// Based on TSLib/Full/GenerationWindow.cs and RingQueue.cs.
#ifndef MSSV_TS_RECEIVE_WINDOW_H
#define MSSV_TS_RECEIVE_WINDOW_H
#include "mssv/ts_packet.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>

namespace mssv::ts {
// This window deliberately preserves the legacy mapping used before
// authentication. It is not a general replay-protection implementation.
template<std::uint32_t Width>
class ReceiveWindow final {
    static_assert(Width > 0 && Width <= 32768);
public:
    static constexpr std::uint32_t modulus = 65536;
    [[nodiscard]] std::uint16_t base() const noexcept { return base_; }
    [[nodiscard]] std::uint32_t generation() const noexcept { return generation_; }
    [[nodiscard]] bool exhausted() const noexcept { return exhausted_; }

    [[nodiscard]] std::int32_t mapped_index(std::uint16_t id) const noexcept
    {
        const auto diff = static_cast<std::int32_t>(id) - base_;
        return next_generation(id) ? diff + static_cast<std::int32_t>(modulus) : diff;
    }
    [[nodiscard]] std::optional<std::uint32_t> candidate_generation(std::uint16_t id) const noexcept
    {
        if (exhausted_ || (next_generation(id) && generation_ == std::numeric_limits<std::uint32_t>::max()))
            return std::nullopt;
        return generation_ + (next_generation(id) ? 1u : 0u);
    }
    [[nodiscard]] bool in_window(std::uint16_t id) const noexcept
    {
        const auto index = mapped_index(id);
        return !exhausted_ && index >= 0 && static_cast<std::uint32_t>(index) < Width &&
            candidate_generation(id).has_value();
    }
    [[nodiscard]] bool advance(std::uint32_t amount) noexcept
    {
        if (exhausted_ || amount > modulus) return false;
        const auto next = static_cast<std::uint32_t>(base_) + amount;
        if (next >= modulus && generation_ == std::numeric_limits<std::uint32_t>::max()) {
            exhausted_ = true;
            return false;
        }
        if (next >= modulus) ++generation_;
        base_ = static_cast<std::uint16_t>(next % modulus);
        return true;
    }
    // Voice follows managed SetAndDrag exactly, including its legacy
    // wrap behavior: an accepted wrapped ID does not move the base.
    // Keep this explicit until live parity/replay behavior is established.
    [[nodiscard]] bool accept_legacy_voice(std::uint16_t id) noexcept
    {
        if (!in_window(id)) return false;
        if (id < base_) return true;
        return advance(static_cast<std::uint32_t>(id) - base_ + 1);
    }
    void reset() noexcept { base_ = 0; generation_ = 0; exhausted_ = false; }
private:
    [[nodiscard]] bool next_generation(std::uint16_t id) const noexcept
    {
        return base_ > modulus - Width &&
            static_cast<std::uint32_t>(id) < static_cast<std::uint32_t>(base_) + Width - modulus;
    }
    std::uint16_t base_ = 0;
    std::uint32_t generation_ = 0;
    bool exhausted_ = false;
};

// One authenticated command lane. Caller must authenticate and verify
// generation before insert. No automatic ACK before authentication.
// Fixed capacity; the payload object must be trivially copyable and
// default-constructible. Span count mirrors managed RingQueue.Count.
template<class T, std::size_t Width = 128>
class CommandReceiveQueue final {
    static_assert(Width > 0 && Width <= 32768);
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T> &&
        std::is_nothrow_copy_assignable_v<T>);
public:
    enum class Status { old, duplicate, accepted, outside, exhausted };
    [[nodiscard]] const ReceiveWindow<Width>& window() const noexcept { return window_; }
    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] std::size_t occupied() const noexcept { return occupied_; }
    [[nodiscard]] static bool should_ack(Status status) noexcept
    {
        return status == Status::old || status == Status::duplicate || status == Status::accepted;
    }
    [[nodiscard]] Status classify(std::uint16_t id) const noexcept
    {
        if (!window_.candidate_generation(id)) return Status::exhausted;
        const auto index = window_.mapped_index(id);
        if (index < 0) return Status::old;
        if (static_cast<std::size_t>(index) >= Width) return Status::outside;
        return present_[local(static_cast<std::size_t>(index))] ? Status::duplicate : Status::accepted;
    }
    [[nodiscard]] Status insert(std::uint16_t id, const T& packet) noexcept
    {
        const auto status = classify(id);
        if (status != Status::accepted) return status;
        const auto index = static_cast<std::size_t>(window_.mapped_index(id));
        const auto pos = local(index);
        values_[pos] = packet;
        present_[pos] = true;
        ++occupied_;
        if (index + 1 > count_) count_ = index + 1;
        return status;
    }
    [[nodiscard]] const T* peek(std::size_t index) const noexcept
    {
        if (index >= count_ || !present_[local(index)]) return nullptr;
        return &values_[local(index)];
    }
    [[nodiscard]] bool pop(T& packet) noexcept
    {
        const auto* first = peek(0);
        if (!first || !window_.advance(1)) return false;
        packet = *first;
        present_[head_] = false;
        values_[head_] = T{};
        head_ = (head_ + 1) % Width;
        --count_;
        --occupied_;
        return true;
    }
    // Only at a fresh empty generation-zero lane. A bootstrap owner
    // consumed command ID 0 under the public key, not the session key.
    [[nodiscard]] bool skip_initial(std::uint16_t count=1) noexcept
    {
        if(count_||occupied_||window_.base()!=0||window_.generation()!=0||
            window_.exhausted())return false;
        return count>0&&count<=32&&window_.advance(count);
    }
    void reset() noexcept
    {
        values_ = {};
        present_ = {};
        head_ = count_ = occupied_ = 0;
        window_.reset();
    }
private:
    [[nodiscard]] std::size_t local(std::size_t index) const noexcept { return (head_ + index) % Width; }
    ReceiveWindow<Width> window_;
    std::array<T, Width> values_{};
    std::array<bool, Width> present_{};
    std::size_t head_ = 0, count_ = 0, occupied_ = 0;
};
} // namespace mssv::ts
#endif
