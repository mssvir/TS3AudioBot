// Licensed under the Open Software License v. 3.0.
#include "mssv/opus_stream.h"
#include "mssv/pcm_frame.h"

#include <opus.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <new>
#include <span>

struct mssv_opus_stream {
    explicit mssv_opus_stream(uint32_t channels) noexcept : frame(channels) {}
    mssv::PcmFrame frame;
    std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> encoder{nullptr, opus_encoder_destroy};
    // Aligned host-endian buffer; avoid casting unaligned little-endian bytes.
    std::array<opus_int16, mssv::PcmFrame::samples_per_channel * 2> samples{};
    bool poisoned = false;
};

namespace {
bool valid_bitrate(int32_t bitrate) noexcept { return bitrate >= 1000 && bitrate <= 255000; }
}

uint32_t mssv_opus_abi_version(void) { return MSSV_OPUS_ABI_VERSION; }
const char* mssv_opus_codec_version_string(void) { return opus_get_version_string(); }

int32_t mssv_opus_create(uint32_t channels, int32_t bitrate, mssv_opus_stream** out)
{
    if (out == nullptr) { return MSSV_OPUS_BAD_ARGUMENT; }
    *out = nullptr;
    if ((channels != 1 && channels != 2) || !valid_bitrate(bitrate)) {
        return MSSV_OPUS_BAD_ARGUMENT;
    }
    std::unique_ptr<mssv_opus_stream> stream{new (std::nothrow) mssv_opus_stream(channels)};
    if (!stream) { return MSSV_OPUS_ALLOCATION_FAILED; }
    int error = OPUS_OK;
    stream->encoder.reset(opus_encoder_create(48000, static_cast<int>(channels),
        channels == 1 ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, &error));
    if (error == OPUS_ALLOC_FAIL) { return MSSV_OPUS_ALLOCATION_FAILED; }
    if (!stream->encoder || error != OPUS_OK ||
        opus_encoder_ctl(stream->encoder.get(), OPUS_SET_BITRATE(bitrate)) != OPUS_OK) {
        return MSSV_OPUS_CODEC_ERROR;
    }
    *out = stream.release();
    return MSSV_OPUS_NEED_MORE;
}

void mssv_opus_destroy(mssv_opus_stream* stream) { delete stream; }

int32_t mssv_opus_set_bitrate(mssv_opus_stream* stream, int32_t bitrate)
{
    if (!stream || !valid_bitrate(bitrate)) { return MSSV_OPUS_BAD_ARGUMENT; }
    if (stream->poisoned) { return MSSV_OPUS_INVALID_STATE; }
    if (opus_encoder_ctl(stream->encoder.get(), OPUS_SET_BITRATE(bitrate)) != OPUS_OK) {
        stream->poisoned = true;
        return MSSV_OPUS_CODEC_ERROR;
    }
    return MSSV_OPUS_NEED_MORE;
}

int32_t mssv_opus_push(mssv_opus_stream* stream,
    const uint8_t* input, uint32_t input_size, uint32_t* consumed,
    uint8_t* output, uint32_t capacity, uint32_t* packet_size)
{
    if (consumed) { *consumed = 0; }
    if (packet_size) { *packet_size = 0; }
    if (!stream || !consumed || !packet_size || consumed == packet_size ||
        (!input && input_size != 0) || input_size > MSSV_OPUS_MAX_INPUT ||
        !output || capacity < MSSV_OPUS_PACKET_CAPACITY) {
        return MSSV_OPUS_BAD_ARGUMENT;
    }
    if (stream->poisoned) { return MSSV_OPUS_INVALID_STATE; }
    if (input_size != 0) {
        *consumed = static_cast<uint32_t>(stream->frame.append({input, input_size}));
    }
    if (!stream->frame.ready()) { return MSSV_OPUS_NEED_MORE; }
    const auto bytes = stream->frame.view();
    for (std::size_t i = 0; i < bytes.size() / 2; ++i) {
        const int32_t bits = static_cast<int32_t>(bytes[i * 2]) |
                             (static_cast<int32_t>(bytes[i * 2 + 1]) << 8);
        stream->samples[i] = static_cast<opus_int16>(bits >= 32768 ? bits - 65536 : bits);
    }
    // Never use PCM input byte length as max_data_bytes. Fixed packet ceiling
    // is no larger than the caller's validated actual output capacity.
    const auto limit = static_cast<opus_int32>(std::min(capacity, MSSV_OPUS_PACKET_CAPACITY));
    const auto size = opus_encode(stream->encoder.get(), stream->samples.data(),
        static_cast<int>(mssv::PcmFrame::samples_per_channel), output, limit);
    if (size <= 0 || size > limit) {
        stream->poisoned = true;
        return MSSV_OPUS_CODEC_ERROR;
    }
    *packet_size = static_cast<uint32_t>(size);
    stream->frame.reset();
    return MSSV_OPUS_PACKET;
}

int32_t mssv_opus_reset(mssv_opus_stream* stream)
{
    if (!stream) { return MSSV_OPUS_BAD_ARGUMENT; }
    stream->frame.reset();
    if (opus_encoder_ctl(stream->encoder.get(), OPUS_RESET_STATE) != OPUS_OK) {
        stream->poisoned = true;
        return MSSV_OPUS_CODEC_ERROR;
    }
    stream->poisoned = false;
    return MSSV_OPUS_NEED_MORE;
}
