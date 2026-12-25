// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_FRAME_H
#define MSSV_PCM_FRAME_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace mssv {
// One 20 ms frame at 48 kHz, signed 16-bit little-endian. Accepts arbitrary
// byte fragmentation (even half a sample). No allocations or retained input
// pointers. A full frame remains available until the caller consumes it.
class PcmFrame final {
public:
    static constexpr std::size_t samples_per_channel = 960;
    static constexpr std::size_t maximum_bytes = samples_per_channel * 2 * 2;

    explicit PcmFrame(unsigned channels) noexcept
        : frame_bytes_(channels == 1 || channels == 2 ? samples_per_channel * channels * 2 : 0) {}

    [[nodiscard]] bool valid() const noexcept { return frame_bytes_ != 0; }
    [[nodiscard]] std::size_t frame_bytes() const noexcept { return frame_bytes_; }
    [[nodiscard]] std::size_t pending() const noexcept { return used_; }
    [[nodiscard]] bool ready() const noexcept { return valid() && used_ == frame_bytes_; }

    [[nodiscard]] std::size_t append(std::span<const std::uint8_t> input) noexcept
    {
        const auto count = std::min(input.size(), frame_bytes_ - used_);
        if (count != 0) {
            std::memcpy(bytes_.data() + used_, input.data(), count);
            used_ += count;
        }
        return count;
    }

    [[nodiscard]] std::span<const std::uint8_t> view() const noexcept
    {
        return ready() ? std::span<const std::uint8_t>{bytes_.data(), frame_bytes_}
                       : std::span<const std::uint8_t>{};
    }

    // Serialized processing stage may modify only a complete frame.
    [[nodiscard]] std::span<std::uint8_t> mutable_view() noexcept
    {
        return ready() ? std::span<std::uint8_t>{bytes_.data(), frame_bytes_}
                       : std::span<std::uint8_t>{};
    }

    // Drop a complete frame after successful encoding, or partial audio on
    // an explicit discontinuity. Old bytes are never exposed via view().
    void reset() noexcept { used_ = 0; }
    [[nodiscard]] std::size_t discard() noexcept
    {
        const auto count=used_;reset();return count;
    }

private:
    std::array<std::uint8_t, maximum_bytes> bytes_{};
    std::size_t frame_bytes_;
    std::size_t used_ = 0;
};
} // namespace mssv
#endif
