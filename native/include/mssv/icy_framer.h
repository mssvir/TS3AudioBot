// Licensed under the Open Software License v. 3.0.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace mssv {
// Serialized, incremental ICY wire demultiplexer. Audio is delivered as a
// borrowed span; metadata is bounded by the 8-bit wire length (255*16).
// The sink consumes a whole span or reports failure. On failure the caller
// retires the stream generation; no guessed frame boundary is permitted.
class IcyFramer final {
public:
    enum class State { audio, length, metadata, ended, failed };
    explicit IcyFramer(std::uint32_t interval) noexcept
        : interval_(interval), remaining_(interval),
          state_(interval ? State::audio : State::failed) {}
    [[nodiscard]] State state() const noexcept { return state_; }
    template<class Audio, class Metadata>
    [[nodiscard]] bool feed(std::span<const std::uint8_t> bytes, Audio&& audio, Metadata&& metadata) {
        if (state_ == State::failed || state_ == State::ended) return false;
        try {
            while (!bytes.empty()) {
                if (state_ == State::audio) {
                    const auto n = std::min<std::size_t>(remaining_, bytes.size());
                    if (!audio(bytes.first(n))) return fail();
                    remaining_ -= static_cast<std::uint32_t>(n);
                    bytes = bytes.subspan(n);
                    if (!remaining_) state_ = State::length;
                } else if (state_ == State::length) {
                    meta_size_ = std::size_t(bytes.front()) * 16;
                    bytes = bytes.subspan(1);
                    meta_used_ = 0;
                    if (meta_size_) state_ = State::metadata;
                    else next_frame();
                } else {
                    const auto n = std::min(meta_size_ - meta_used_, bytes.size());
                    std::copy_n(bytes.begin(), n, meta_.begin() + meta_used_);
                    meta_used_ += n;
                    bytes = bytes.subspan(n);
                    if (meta_used_ == meta_size_) {
                        auto size = meta_size_;
                        while (size && meta_[size - 1] == 0) --size;
                        // Advance before callback; failure is terminal. No
                        // partial metadata is ever exposed.
                        next_frame();
                        if (!metadata(std::span<const std::uint8_t>(meta_.data(), size))) return fail();
                    }
                }
            }
            return true;
        } catch (...) { return fail(); }
    }
    [[nodiscard]] bool finish() noexcept {
        if (state_ != State::audio || remaining_ != interval_) return fail();
        state_ = State::ended;
        return true;
    }
    void abort() noexcept { (void)fail(); }
private:
    void next_frame() noexcept { remaining_ = interval_; state_ = State::audio; }
    bool fail() noexcept { state_ = State::failed; return false; }
    std::uint32_t interval_, remaining_;
    State state_;
    std::size_t meta_size_ = 0, meta_used_ = 0;
    std::array<std::uint8_t, 255 * 16> meta_{};
};
}
