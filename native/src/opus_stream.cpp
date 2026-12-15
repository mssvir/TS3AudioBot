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


struct mssv_opus_decoder {
    explicit mssv_opus_decoder(uint32_t c) noexcept : channels(c) {}
    uint32_t channels;
    std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)> codec{nullptr, opus_decoder_destroy};
    bool poisoned=false;
};

int32_t mssv_opus_decoder_create(uint32_t channels, mssv_opus_decoder** out)
{
    if (!out) return MSSV_OPUS_BAD_ARGUMENT;
    *out=nullptr;
    if (channels!=1 && channels!=2) return MSSV_OPUS_BAD_ARGUMENT;
    std::unique_ptr<mssv_opus_decoder> decoder{new (std::nothrow) mssv_opus_decoder(channels)};
    if (!decoder) return MSSV_OPUS_ALLOCATION_FAILED;
    int error=OPUS_OK;
    decoder->codec.reset(opus_decoder_create(48000,static_cast<int>(channels),&error));
    if (error==OPUS_ALLOC_FAIL) return MSSV_OPUS_ALLOCATION_FAILED;
    if (!decoder->codec || error!=OPUS_OK) return MSSV_OPUS_CODEC_ERROR;
    *out=decoder.release();
    return MSSV_OPUS_NEED_MORE;
}
void mssv_opus_decoder_destroy(mssv_opus_decoder* decoder) { delete decoder; }

int32_t mssv_opus_decoder_reset(mssv_opus_decoder* decoder)
{
    if (!decoder) return MSSV_OPUS_BAD_ARGUMENT;
    if (opus_decoder_ctl(decoder->codec.get(),OPUS_RESET_STATE)!=OPUS_OK) {
        decoder->poisoned=true;
        return MSSV_OPUS_CODEC_ERROR;
    }
    decoder->poisoned=false;
    return MSSV_OPUS_NEED_MORE;
}

int32_t mssv_opus_decode(mssv_opus_decoder* decoder,
    const uint8_t* input, uint32_t input_size, uint8_t* output,
    uint32_t capacity, uint32_t* pcm_size)
{
    if (pcm_size) *pcm_size=0;
    if (!decoder || !input || !input_size || input_size>MSSV_OPUS_DECODE_MAX_PACKET ||
        !output || !pcm_size) return MSSV_OPUS_BAD_ARGUMENT;
    if (decoder->poisoned) return MSSV_OPUS_INVALID_STATE;
    const auto frames=opus_packet_get_nb_samples(input,static_cast<opus_int32>(input_size),48000);
    if (frames<=0 || frames>static_cast<int>(MSSV_OPUS_DECODE_MAX_FRAMES))
        return MSSV_OPUS_BAD_ARGUMENT;
    if (capacity<static_cast<uint32_t>(frames)*4u) return MSSV_OPUS_BAD_ARGUMENT;
    // Bounded aligned scratch; invalid packets never expose partial PCM.
    std::array<opus_int16,MSSV_OPUS_DECODE_MAX_FRAMES*2u> samples{};
    const auto decoded=opus_decode(decoder->codec.get(),input,static_cast<opus_int32>(input_size),
        samples.data(),frames,0);
    if (decoded!=frames) {
        decoder->poisoned=true;
        return MSSV_OPUS_CODEC_ERROR;
    }
    for (int i=0;i<frames;++i) {
        const auto index=static_cast<std::size_t>(i)*decoder->channels;
        const auto left=static_cast<uint16_t>(samples[index]);
        const auto right=static_cast<uint16_t>(samples[index+decoder->channels-1u]);
        const auto offset=static_cast<std::size_t>(i)*4u;
        output[offset]=static_cast<uint8_t>(left);
        output[offset+1]=static_cast<uint8_t>(left>>8);
        output[offset+2]=static_cast<uint8_t>(right);
        output[offset+3]=static_cast<uint8_t>(right>>8);
    }
    *pcm_size=static_cast<uint32_t>(frames)*4u;
    return MSSV_OPUS_PACKET;
}
