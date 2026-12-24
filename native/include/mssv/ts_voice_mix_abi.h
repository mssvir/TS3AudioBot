// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_VOICE_MIX_ABI_H
#define MSSV_TS_VOICE_MIX_ABI_H
#include <stdint.h>
#if defined(__GNUC__)
#define MSSV_VOICE_MIX_API __attribute__((visibility("default")))
#else
#define MSSV_VOICE_MIX_API
#endif
#ifdef __cplusplus
extern "C" {
#endif

#define MSSV_VOICE_MIX_ABI_VERSION 1u
#define MSSV_VOICE_MIX_SENDERS 8u
#define MSSV_VOICE_MIX_READ_CAPACITY 32768u
#define MSSV_VOICE_MIX_MULTI_READ_CAPACITY 4096u

typedef struct mssv_voice_mix mssv_voice_mix;
enum mssv_voice_mix_status {
    MSSV_VOICE_MIX_OK=0,
    MSSV_VOICE_MIX_QUEUED=1,
    MSSV_VOICE_MIX_PARTIAL=2,
    MSSV_VOICE_MIX_ABSENT=3,
    MSSV_VOICE_MIX_INVALID=-1,
    MSSV_VOICE_MIX_STALE=-2,
    MSSV_VOICE_MIX_UNSUPPORTED=-3,
    MSSV_VOICE_MIX_CAPACITY=-4,
    MSSV_VOICE_MIX_CODEC_ERROR=-5,
    MSSV_VOICE_MIX_OVERFLOW=-6,
    MSSV_VOICE_MIX_ALLOCATION_FAILED=-7
};

/* Explicitly owned, optional receive/mix boundary. No socket, worker,
 * recording, playback or callback. Caller must authenticate/admit sender,
 * endpoint, epoch, sequence and rate before push and serialize all calls
 * (including destroy) per handle. New handles belong to new owners.
 * All pointers must refer to valid disjoint storage for the call duration.
 * No input/output pointers retained. PCM buffered in bounded memory;
 * retirement logically discards audio, not a secure-memory erase. */
MSSV_VOICE_MIX_API uint32_t mssv_voice_mix_abi_version(void);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_create(mssv_voice_mix** out);
MSSV_VOICE_MIX_API void mssv_voice_mix_destroy(mssv_voice_mix* session);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_begin(mssv_voice_mix* session,uint64_t epoch);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_close(mssv_voice_mix* session,uint64_t epoch);
/* S2C payload: voice ID, sender ID, codec, Opus bytes; whisper is 0 or 1.
 * Clock is monotonic within epoch. Partial/overflow consumed the codec
 * input; never retry the packet. Maximum 8 registered senders. */
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_push(mssv_voice_mix* session,uint64_t epoch,
    uint32_t whisper,const uint8_t* payload,uint32_t bytes,uint64_t now_ms);
/* Output is stereo signed LE16, 48 kHz. Zero length is valid; null buffer
 * allowed only then. Size zero on failure; no bytes written on rejection.
 * Multiple registered senders cap a read at 4096 bytes. */
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_pull(mssv_voice_mix* session,uint64_t epoch,
    uint8_t* pcm,uint32_t capacity,uint32_t* written);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_remove(mssv_voice_mix* session,uint64_t epoch,uint32_t sender);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_expire(mssv_voice_mix* session,uint64_t epoch,
    uint64_t now_ms,uint64_t idle_ms,uint32_t* removed);
MSSV_VOICE_MIX_API int32_t mssv_voice_mix_count(mssv_voice_mix* session,uint64_t epoch,uint32_t* count);
#ifdef __cplusplus
}
#endif
#endif
