// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_processing.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(__SSE2__) && (defined(__x86_64__) || defined(__i386__))
#include <emmintrin.h>
#define MSSV_PCM_HAVE_SSE2 1
#endif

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

template<bool Saturate>
void apply_gain(uint8_t* pcm, uint32_t length, float gain) noexcept
{
    uint32_t offset = 0;
#if defined(MSSV_PCM_HAVE_SSE2)
    const auto factor = _mm_set1_ps(gain);
    const auto to_samples = [factor](__m128i signed_samples) {
        auto values = _mm_mul_ps(_mm_cvtepi32_ps(signed_samples), factor);
        if constexpr (Saturate) {
            values = _mm_min_ps(_mm_max_ps(values, _mm_set1_ps(-32768.0f)), _mm_set1_ps(32767.0f));
        }
        return _mm_cvttps_epi32(values);
    };
    for (; length - offset >= 16u; offset += 16u) {
        const auto samples = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pcm + offset));
        const auto signs = _mm_srai_epi16(samples, 15);
        const auto low = to_samples(_mm_unpacklo_epi16(samples, signs));
        const auto high = to_samples(_mm_unpackhi_epi16(samples, signs));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(pcm + offset), _mm_packs_epi32(low, high));
    }
#endif
    for (; offset < length; offset += 2u) {
        float sample = static_cast<float>(load_s16le(pcm + offset)) * gain;
        if constexpr (Saturate) {
            // Clamp before integer conversion, including a finite gain whose product overflows.
            sample = std::clamp(sample, -32768.0f, 32767.0f);
        }
        store_s16le(pcm + offset, static_cast<int32_t>(sample));
    }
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
    // Attenuation cannot exceed the signed 16-bit range. Both paths use
    // binary32 multiplication and truncation toward zero like VolumePipe.
    if (gain < 1.0f) {
        apply_gain<false>(pcm, length, gain);
    } else {
        apply_gain<true>(pcm, length, gain);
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

uint32_t mssv_pcm_mix_abi_version(void) { return 1u; }

int32_t mssv_pcm_mix_accumulate(const uint8_t* pcm, int32_t* sum, uint32_t samples)
{
    if (samples > MSSV_PCM_MAX_BYTES / 2u || (samples && (!pcm || !sum))) return -1;
    uint32_t i = 0;
#if defined(MSSV_PCM_HAVE_SSE2)
    for (; samples - i >= 8u; i += 8u) {
        const auto input = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pcm + i * 2u));
        const auto signs = _mm_srai_epi16(input, 15);
        const auto low = _mm_unpacklo_epi16(input, signs);
        const auto high = _mm_unpackhi_epi16(input, signs);
        auto* dst = reinterpret_cast<__m128i*>(sum + i);
        _mm_storeu_si128(dst, _mm_add_epi32(_mm_loadu_si128(dst), low));
        _mm_storeu_si128(dst + 1, _mm_add_epi32(_mm_loadu_si128(dst + 1), high));
    }
#endif
    for (; i < samples; ++i)
        sum[i] = static_cast<int32_t>(static_cast<uint32_t>(sum[i]) +
            static_cast<uint32_t>(load_s16le(pcm + i * 2u)));
    return 0;
}

int32_t mssv_pcm_mix_finish(const int32_t* sum, uint8_t* pcm, uint32_t samples)
{
    if (samples > MSSV_PCM_MAX_BYTES / 2u || (samples && (!pcm || !sum))) return -1;
    uint32_t i = 0;
#if defined(MSSV_PCM_HAVE_SSE2)
    for (; samples - i >= 8u; i += 8u) {
        const auto* src = reinterpret_cast<const __m128i*>(sum + i);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(pcm + i * 2u),
            _mm_packs_epi32(_mm_loadu_si128(src), _mm_loadu_si128(src + 1)));
    }
#endif
    for (; i < samples; ++i)
        store_s16le(pcm + i * 2u, std::clamp(sum[i], int32_t{-32768}, int32_t{32767}));
    return 0;
}
