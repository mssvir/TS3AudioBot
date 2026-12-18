#include "mssv/native_audio_pipeline.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Pipeline = mssv::NativeAudioPipeline;
using Scheduler = mssv::AudioPacketScheduler;
using Stream = std::unique_ptr<mssv_opus_stream, decltype(&mssv_opus_destroy)>;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

Stream reference(unsigned channels, int bitrate)
{
    mssv_opus_stream* raw = nullptr;
    expect(mssv_opus_create(channels, bitrate, &raw) == 0 && raw, "reference create");
    return Stream(raw, mssv_opus_destroy);
}

void equal_packet(mssv_opus_stream* ref, std::span<const std::uint8_t> input,
                  float gain, const Pipeline::Packet& packet)
{
    std::vector<std::uint8_t> frame(input.begin(), input.end());
    expect(mssv_pcm_adjust_volume(frame.data(), static_cast<std::uint32_t>(frame.size()), gain) == 0,
        "reference gain");
    std::array<std::uint8_t, MSSV_OPUS_PACKET_CAPACITY> expected{};
    std::uint32_t used = 0, size = 0;
    expect(mssv_opus_push(ref, frame.data(), static_cast<std::uint32_t>(frame.size()),
        &used, expected.data(), static_cast<std::uint32_t>(expected.size()), &size) == MSSV_OPUS_PACKET,
        "reference encode");
    expect(used == frame.size() && size == packet.size &&
        std::equal(expected.begin(), expected.begin() + size, packet.bytes.begin()), "exact packet parity");
}

void exercise(unsigned channels)
{
    constexpr int bitrate = 32000;
    const std::size_t frame_bytes = channels * 1920u;
    Pipeline pipeline(channels, bitrate);
    auto ref = reference(channels, bitrate);
    expect(pipeline.valid(), "valid");
    expect(!pipeline.set_gain(-1) && !pipeline.set_gain(std::numeric_limits<float>::infinity())
        && !pipeline.set_bitrate(0), "invalid controls");
    expect(pipeline.set_gain(0.5f), "gain");
    std::vector<std::uint8_t> input(frame_bytes * 6 + 17);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<std::uint8_t>((i * 31u + i / 7u) & 255u);
    auto bytes = std::span<const std::uint8_t>{input};
    auto f = pipeline.push(bytes.first(1));
    expect(f.status == Pipeline::Input::accepted && f.consumed == 1, "odd fragment");
    f = pipeline.push(bytes.subspan(1));
    expect(f.status == Pipeline::Input::backpressure && f.consumed == 4 * frame_bytes - 1
        && pipeline.queued() == 4 && pipeline.pending_pcm_bytes() == 0, "bounded prefix");
    std::size_t offset = f.consumed + 1;
    Pipeline::Packet out;
    expect(pipeline.poll(0, out).schedule.action == Scheduler::Action::paused, "paused");
    pipeline.resume();
    for (std::size_t i = 0; i < 6; ++i) {
        const auto time = i * Scheduler::period_ns;
        auto d = pipeline.poll(time, out);
        expect(d.status == Pipeline::Output::scheduled && d.schedule.action == Scheduler::Action::packet,
            "scheduled packet");
        equal_packet(ref.get(), bytes.subspan(i * frame_bytes, frame_bytes), 0.5f, out);
        if (offset < input.size()) {
            f = pipeline.push(bytes.subspan(offset));
            expect(f.status == Pipeline::Input::accepted || f.status == Pipeline::Input::backpressure,
                "retry unconsumed suffix");
            offset += f.consumed;
        }
    }
    expect(offset == input.size() && pipeline.queued() == 0 && pipeline.pending_pcm_bytes() == 17, "terminal tail");
    expect(pipeline.finish() == 17 && pipeline.finish() == 0, "explicit tail report");
    expect(pipeline.push(bytes.first(1)).status == Pipeline::Input::finished, "no input after EOF");
    const auto eof = pipeline.poll(6 * Scheduler::period_ns, out);
    expect(eof.status == Pipeline::Output::drained && !eof.schedule.underrun && out.size == 0, "drained not underrun");
    expect(pipeline.discontinuity() && pipeline.set_gain(1.0f) && pipeline.set_bitrate(64000), "seek and controls");
    auto fresh = reference(channels, 64000);
    f = pipeline.push(bytes.first(frame_bytes));
    expect(f.consumed == frame_bytes, "new source");
    expect(pipeline.poll(7 * Scheduler::period_ns, out).schedule.action == Scheduler::Action::packet, "new epoch");
    equal_packet(fresh.get(), bytes.first(frame_bytes), 1.0f, out);
    expect(pipeline.push(bytes.first(frame_bytes + 1)).consumed == frame_bytes + 1, "queued before stop");
    expect(pipeline.stop() && pipeline.queued() == 0 && pipeline.pending_pcm_bytes() == 0, "stop clears");
    expect(pipeline.poll(8 * Scheduler::period_ns, out).schedule.action == Scheduler::Action::paused, "stop paused");
}
}

int main()
{
    try {
        Pipeline invalid(3, 32000);
        const std::array<std::uint8_t, 1> byte{0};
        expect(!invalid.valid() && invalid.push(byte).status == Pipeline::Input::failed
            && !invalid.discontinuity(), "invalid constructor");
        exercise(1);
        exercise(2);
        std::cout << "mssv native audio pipeline tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
