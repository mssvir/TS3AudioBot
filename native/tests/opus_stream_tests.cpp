#include "mssv/opus_stream.h"
#include <opus.h>

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Stream = std::unique_ptr<mssv_opus_stream, decltype(&mssv_opus_destroy)>;
using Encoder = std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)>;
using Decoder = std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)>;

void expect(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

Stream create(uint32_t channels, int32_t bitrate)
{
    mssv_opus_stream* raw = nullptr;
    expect(mssv_opus_create(channels, bitrate, &raw) == 0 && raw, "create");
    return Stream(raw, mssv_opus_destroy);
}

void compare(uint32_t channels, int32_t bitrate)
{
    auto stream = create(channels, bitrate);
    int error = OPUS_OK;
    Encoder direct(opus_encoder_create(48000, static_cast<int>(channels),
        channels == 1 ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, &error), opus_encoder_destroy);
    expect(direct && error == OPUS_OK, "reference encoder");
    expect(opus_encoder_ctl(direct.get(), OPUS_SET_BITRATE(bitrate)) == OPUS_OK, "reference bitrate");
    Decoder decoder(opus_decoder_create(48000, static_cast<int>(channels), &error), opus_decoder_destroy);
    expect(decoder && error == OPUS_OK, "decoder");
    std::vector<opus_int16> samples(960u * channels);
    std::vector<uint8_t> pcm(samples.size() * 2);
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY + 2> actual{};
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY> expected{};
    std::vector<opus_int16> decoded(samples.size());
    for (unsigned frame = 0; frame < 20; ++frame) {
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = static_cast<opus_int16>(static_cast<int>((i * 113u + frame * 177u) % 60001u) - 30000);
            auto bits = static_cast<uint16_t>(samples[i]);
            pcm[2 * i] = static_cast<uint8_t>(bits & 255u);
            pcm[2 * i + 1] = static_cast<uint8_t>(bits >> 8);
        }
        if (frame == 10) {
            expect(mssv_opus_set_bitrate(stream.get(), 64000) == 0, "change bitrate");
            expect(opus_encoder_ctl(direct.get(), OPUS_SET_BITRATE(64000)) == OPUS_OK, "reference change");
        }
        actual.fill(0x5a);
        uint32_t used = 42, packet = 42;
        expect(mssv_opus_push(stream.get(), pcm.data(), 3, &used, actual.data() + 1,
            MSSV_OPUS_PACKET_CAPACITY - 1, &packet) == MSSV_OPUS_BAD_ARGUMENT &&
            used == 0 && packet == 0, "reject short capacity without consumption");
        expect(mssv_opus_push(stream.get(), pcm.data(), 3, &used, actual.data() + 1,
            MSSV_OPUS_PACKET_CAPACITY, &packet) == MSSV_OPUS_NEED_MORE && used == 3 && packet == 0, "fragment");
        expect(mssv_opus_push(stream.get(), pcm.data() + 3, static_cast<uint32_t>(pcm.size() - 3),
            &used, actual.data() + 1, MSSV_OPUS_PACKET_CAPACITY, &packet) == MSSV_OPUS_PACKET &&
            used == pcm.size() - 3, "complete packet");
        const auto count = opus_encode(direct.get(), samples.data(), 960, expected.data(), expected.size());
        expect(count > 0 && packet == static_cast<uint32_t>(count), "exact reference length");
        expect(std::equal(expected.begin(), expected.begin() + count, actual.begin() + 1), "exact reference packet");
        expect(actual.front() == 0x5a && actual.back() == 0x5a, "output boundary canaries");
        expect(opus_decode(decoder.get(), actual.data() + 1, static_cast<int>(packet),
            decoded.data(), 960, 0) == 960, "decode 20 ms");
    }

    uint32_t used = 0, packet = 0;
    expect(mssv_opus_push(stream.get(), pcm.data(), 1, &used, actual.data(),
        MSSV_OPUS_PACKET_CAPACITY, &packet) == 0 && used == 1, "partial before reset");
    expect(mssv_opus_reset(stream.get()) == 0, "reset");
    auto fresh = create(channels, 64000);
    std::array<uint8_t, MSSV_OPUS_PACKET_CAPACITY> fresh_packet{};
    uint32_t fresh_size = 0;
    expect(mssv_opus_push(stream.get(), pcm.data(), static_cast<uint32_t>(pcm.size()), &used,
        actual.data(), MSSV_OPUS_PACKET_CAPACITY, &packet) == 1 && used == pcm.size(), "after reset");
    expect(mssv_opus_push(fresh.get(), pcm.data(), static_cast<uint32_t>(pcm.size()), &used,
        fresh_packet.data(), fresh_packet.size(), &fresh_size) == 1, "fresh reference");
    expect(packet == fresh_size && std::equal(fresh_packet.begin(), fresh_packet.begin() + fresh_size,
        actual.begin()), "reset drops partial and preserves bitrate");
}
}

int main()
{
    try {
        expect(mssv_opus_abi_version() == MSSV_OPUS_ABI_VERSION, "ABI");
        expect(mssv_opus_codec_version_string() != nullptr &&
            mssv_opus_codec_version_string() == opus_get_version_string(), "same loaded codec version address");
        mssv_opus_stream* raw = nullptr;
        expect(mssv_opus_create(3, 32000, &raw) == MSSV_OPUS_BAD_ARGUMENT && !raw, "invalid channels");
        expect(mssv_opus_create(2, 0, &raw) == MSSV_OPUS_BAD_ARGUMENT && !raw, "invalid bitrate");
        compare(1, 16384);
        compare(2, 32768);
        mssv_opus_destroy(nullptr);
        std::cout << "mssv Opus stream tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
