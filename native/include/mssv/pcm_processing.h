// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_PROCESSING_H
#define MSSV_PCM_PROCESSING_H

#include <stdint.h>

#if defined(__GNUC__)
#define MSSV_PCM_API __attribute__((visibility("default")))
#else
#define MSSV_PCM_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MSSV_PCM_ABI_VERSION 1u
#define MSSV_PCM_MAX_BYTES (1024u * 1024u)

/* Independent, experimental PCM ABI. All buffers are signed 16-bit
 * little-endian PCM. Caller owns valid nonoverlapping memory for each
 * concurrent call. No allocations, locks or retained pointers.
 * Return 0 on success, -1 for invalid arguments. Rejected calls do
 * not modify the buffer. Odd lengths, nonfinite/negative gain and
 * lengths exceeding MSSV_PCM_MAX_BYTES are outside the contract. */
MSSV_PCM_API uint32_t mssv_pcm_abi_version(void);
MSSV_PCM_API int32_t mssv_pcm_adjust_volume(uint8_t* pcm, uint32_t length, float gain);

/* Expand mono to stereo in place, duplicating each sample. Caller
 * supplies capacity in bytes, at least twice input_length. On success
 * exactly 2*input_length bytes are valid; bytes beyond that are untouched.
 * Both capacity and input_length are bounded. */
MSSV_PCM_API int32_t mssv_pcm_mono_to_stereo(uint8_t* pcm, uint32_t input_length, uint32_t capacity);

/* Additive mix ABI; independent version, existing PCM ABI unchanged.
 * Each operation uses samples (not bytes), at most MAX_BYTES/2.
 * Caller provides nonoverlapping PCM and aligned int32 accumulator arrays
 * of at least samples elements. Accumulation wraps modulo 2^32 like the
 * unchecked managed int loop; clipping occurs only at finish.
 * Zero samples permit null pointers. Invalid lengths/nulls fail before writes.
 */
MSSV_PCM_API uint32_t mssv_pcm_mix_abi_version(void);
MSSV_PCM_API int32_t mssv_pcm_mix_accumulate(const uint8_t* pcm, int32_t* sum, uint32_t samples);
MSSV_PCM_API int32_t mssv_pcm_mix_finish(const int32_t* sum, uint8_t* pcm, uint32_t samples);

#ifdef __cplusplus
}
#endif
#endif
