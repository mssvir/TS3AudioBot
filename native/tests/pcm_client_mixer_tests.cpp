// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_client_mixer.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
void expect(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}
using Frame = std::array<std::uint8_t, 4>;
constexpr Frame frame(std::int16_t left, std::int16_t right)
{
    const auto l = static_cast<std::uint16_t>(left);
    const auto r = static_cast<std::uint16_t>(right);
    return {static_cast<std::uint8_t>(l), static_cast<std::uint8_t>(l >> 8),
            static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(r >> 8)};
}

void saturation_and_silence()
{
    using Mixer = mssv::PcmClientMixer<3, 4>;
    Mixer mixer;
    std::array<std::uint8_t, 8> out{};
    expect(mixer.push(1, frame(30000, -30000)) == Mixer::Input::accepted, "sender 1");
    expect(mixer.push(2, frame(30000, -30000)) == Mixer::Input::accepted, "sender 2");
    expect(mixer.push(3, frame(-30000, 30000)) == Mixer::Input::accepted, "sender 3");
    expect(mixer.push(1, frame(123, -456)) == Mixer::Input::accepted, "longer sender");
    expect(mixer.pull(out) == 8, "longest sender dictates output");
    const auto sum = frame(30000, -30000);
    const auto tail = frame(123, -456);
    for (std::size_t i = 0; i < 4; ++i) {
        expect(out[i] == sum[i], "sum before saturation");
        expect(out[4 + i] == tail[i], "missing sender contributes silence");
    }
    expect(mixer.push(1, frame(32767, -32768)) == Mixer::Input::accepted, "extreme input");
    expect(mixer.push(2, frame(1, -1)) == Mixer::Input::accepted, "overflow input");
    Frame saturated{};
    expect(mixer.pull(saturated) == 4 && saturated == frame(32767, -32768), "clamp both channels");
    out.fill(0x5a);
    expect(mixer.pull(out) == 0, "drained mixer");
    for (const auto b : out) expect(b == 0x5a, "empty pull leaves output untouched");
}

void ring_admission_and_reuse()
{
    using Mixer = mssv::PcmClientMixer<2, 3>;
    Mixer mixer;
    const auto a = frame(10, -10);
    const auto b = frame(20, -20);
    const auto c = frame(30, -30);
    const auto d = frame(40, -40);
    expect(mixer.push(1, a) == Mixer::Input::accepted, "first");
    expect(mixer.push(1, b) == Mixer::Input::accepted, "second");
    expect(mixer.push(1, c) == Mixer::Input::accepted, "third");
    expect(mixer.push(1, d) == Mixer::Input::full, "full ring rejects");
    expect(mixer.size() == 1, "full rejection preserves sender count");
    Frame out{};
    expect(mixer.pull(out) == 4 && out == a, "oldest frame");
    expect(mixer.push(1, d) == Mixer::Input::accepted, "wrap ring");
    const std::array<std::uint8_t, 8> two_frames{};
    expect(mixer.push(1, two_frames) == Mixer::Input::full, "whole input rejected");
    expect(mixer.push(2, frame(0, 0)) == Mixer::Input::accepted, "second sender");
    expect(mixer.push(3, a) == Mixer::Input::capacity, "sender limit");
    expect(mixer.size() == 2, "capacity rejection preserves sender count");
    std::array<std::uint8_t, 3> invalid{0x5a, 0x5a, 0x5a};
    expect(!mixer.pull(invalid).has_value(), "unaligned pull rejected");
    expect(invalid[0] == 0x5a && invalid[1] == 0x5a && invalid[2] == 0x5a, "invalid pull untouched");
    expect(mixer.pull(out) == 4 && out == b, "failed operations preserve queue");
    expect(mixer.pull(out) == 4 && out == c, "wrapped second");
    expect(mixer.pull(out) == 4 && out == d, "wrapped third");
    expect(mixer.push(2, a) == Mixer::Input::accepted, "pending old sender");
    expect(mixer.remove(2) && !mixer.remove(2), "remove once");
    expect(mixer.push(3, d) == Mixer::Input::accepted, "reuse freed slot");
    expect(mixer.pull(out) == 4 && out == d, "no stale PCM after reuse");
    expect(mixer.push(0, a) == Mixer::Input::invalid, "invalid sender");
    expect(mixer.push(3, invalid) == Mixer::Input::invalid, "unaligned input");
    expect(mixer.push(3, {}) == Mixer::Input::invalid, "empty input");
    expect(mixer.push(3, a) == Mixer::Input::accepted, "pending before reset");
    mixer.reset();
    expect(mixer.size() == 0 && mixer.pull(out) == 0, "reset clears pending");
    expect(mixer.push(1, b) == Mixer::Input::accepted, "reuse after reset");
    expect(mixer.pull(out) == 4 && out == b, "no stale PCM after reset");
}
}

int main()
{
    try {
        saturation_and_silence();
        ring_admission_and_reuse();
        std::cout << "mssv PCM client mixer tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
