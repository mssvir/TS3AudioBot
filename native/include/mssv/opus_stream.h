// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_OPUS_STREAM_H
#define MSSV_OPUS_STREAM_H
#include <stdint.h>

#if defined(__GNUC__)
#define MSSV_OPUS_API __attribute__((visibility("default")))
#else
#define MSSV_OPUS_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MSSV_OPUS_ABI_VERSION 1u
#define MSSV_OPUS_PACKET_CAPACITY 1275u
#define MSSV_OPUS_MAX_INPUT (1024u * 1024u)

typedef struct mssv_opus_stream mssv_opus_stream;

enum mssv_opus_status {
    MSSV_OPUS_NEED_MORE = 0,
    MSSV_OPUS_PACKET = 1,
    MSSV_OPUS_BAD_ARGUMENT = -1,
    MSSV_OPUS_CODEC_ERROR = -2,
    MSSV_OPUS_INVALID_STATE = -3,
    MSSV_OPUS_ALLOCATION_FAILED = -4
};

MSSV_OPUS_API uint32_t mssv_opus_abi_version(void);
/* Diagnostic only: borrowed immutable string from the linked libopus.
 * Compare within one process; never free or persist the pointer. */
MSSV_OPUS_API const char* mssv_opus_codec_version_string(void);

/* 48 kHz, 20 ms; mono voice or stereo music, bitrate 1000..255000.
 * out is initialized to null on failure. Independent streams may be used
 * concurrently; operations on one stream require external serialization. */
MSSV_OPUS_API int32_t mssv_opus_create(uint32_t channels, int32_t bitrate,
                                      mssv_opus_stream** out);
MSSV_OPUS_API void mssv_opus_destroy(mssv_opus_stream* stream);
MSSV_OPUS_API int32_t mssv_opus_set_bitrate(mssv_opus_stream* stream, int32_t bitrate);

/* Consume at most the bytes needed for one 20 ms packet. All input is
 * little-endian signed PCM; arbitrary fragmentation is supported. Input,
 * output and scalar output pointers must not overlap. Caller provides at
 * least 1275 writable output bytes, even for an incomplete frame. No
 * output beyond the actual packet is valid. On NEED_MORE, packet_size=0.
 * A codec failure poisons the stream; do not retry consumed bytes. Reset
 * or destroy it. On argument rejection consumed and packet_size are zero
 * and the stream is unchanged. No per-call heap allocation by this wrapper. */
MSSV_OPUS_API int32_t mssv_opus_push(mssv_opus_stream* stream,
    const uint8_t* input, uint32_t input_size, uint32_t* consumed,
    uint8_t* output, uint32_t capacity, uint32_t* packet_size);

/* Drop partial PCM and reset codec prediction state for discontinuities.
 * Keeps configured bitrate. Failure leaves stream poisoned. */
MSSV_OPUS_API int32_t mssv_opus_reset(mssv_opus_stream* stream);

#ifdef __cplusplus
}
#endif
#endif
