// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_processing.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4,
              "PCM parity requires IEEE-754 binary32");

namespace {
int32_t load_s16le(const uint8_t* p) noexcept
{
    const int32_t bits = static_cast<int32_t>(p[0]) |
                         (static_cast<int32_t>(p[1]) << 8);
    return bits >= 32768 ? bits - 65536 : bits;
}

void store_s16le(uint8_t* p, int32_t sample) noexcept
{
    const auto bits = static_cast<uint16_t>(sample);
    p[0] = static_cast<uint8_t>(bits & 0xffu);
    p[1] = static_cast<uint8_t>(bits >> 8);
}

bool valid(const uint8_t* pcm, uint32_t length) noexcept
{
    return length <= MSSV_PCM_MAX_BYTES && (length % 2u) == 0 &&
           (length == 0 || pcm != nullptr);
}
} // namespace

uint32_t mssv_pcm_abi_version(void) { return MSSV_PCM_ABI_VERSION; }

int32_t mssv_pcm_adjust_volume(uint8_t* pcm, uint32_t length, float gain)
{
    if (!valid(pcm, length) || !std::isfinite(gain) || gain < 0.0f) {
        return -1;
    }
    if (length == 0 || gain == 1.0f) {
        return 0;
    }
    if (gain == 0.0f) {
        std::memset(pcm, 0, length);
        return 0;
    }
    for (uint32_t i = 0; i < length; i += 2) {
        // Match VolumePipe.AdjustVolume: binary32 multiply, saturation,
        // truncation toward zero. Clamp before the float-to-int conversion
        // even if a large finite gain produces infinity.
        const float value = static_cast<float>(load_s16le(pcm + i)) * gain;
        const float clipped = std::clamp(value, -32768.0f, 32767.0f);
        store_s16le(pcm + i, static_cast<int32_t>(clipped));
    }
    return 0;
}

int32_t mssv_pcm_mono_to_stereo(uint8_t* pcm, uint32_t input_length, uint32_t capacity)
{
    if (!valid(pcm, input_length) || capacity > MSSV_PCM_MAX_BYTES ||
        input_length > capacity / 2u || (capacity != 0 && pcm == nullptr)) {
        return -1;
    }
    for (uint32_t remaining = input_length; remaining != 0; remaining -= 2u) {
        const uint32_t src = remaining - 2u;
        const uint32_t dst = src * 2u;
        const uint8_t lo = pcm[src];
        const uint8_t hi = pcm[src + 1u];
        pcm[dst] = lo;
        pcm[dst + 1u] = hi;
        pcm[dst + 2u] = lo;
        pcm[dst + 3u] = hi;
    }
    return 0;
}
