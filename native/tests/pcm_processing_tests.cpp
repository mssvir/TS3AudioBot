#include "mssv/pcm_processing.h"

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
void expect(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

void volume_cases()
{
    const std::array<uint8_t, 10> input{0x00,0x80, 0xff,0xff, 0x00,0x00, 0x03,0x00, 0xff,0x7f};
    auto data = input;
    expect(mssv_pcm_adjust_volume(data.data(), data.size(), 1.0f) == 0 && data == input, "unity");
    expect(mssv_pcm_adjust_volume(data.data(), data.size(), 0.5f) == 0 &&
        data == std::array<uint8_t,10>{0x00,0xc0, 0x00,0x00, 0x00,0x00, 0x01,0x00, 0xff,0x3f}, "attenuation");
    data = input;
    expect(mssv_pcm_adjust_volume(data.data(), data.size(), 2.0f) == 0 &&
        data == std::array<uint8_t,10>{0x00,0x80, 0xfe,0xff, 0x00,0x00, 0x06,0x00, 0xff,0x7f}, "saturation");
    data = input;
    expect(mssv_pcm_adjust_volume(data.data(), data.size(), std::numeric_limits<float>::max()) == 0 &&
        data == std::array<uint8_t,10>{0x00,0x80, 0x00,0x80, 0x00,0x00, 0xff,0x7f, 0xff,0x7f}, "overflow saturation");
    expect(mssv_pcm_adjust_volume(data.data(), data.size(), 0.0f) == 0 &&
        data == std::array<uint8_t,10>{}, "mute");
    data = input;
    for (const float invalid : {-1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        expect(mssv_pcm_adjust_volume(data.data(), data.size(), invalid) == -1 && data == input, "invalid gain");
    }
    expect(mssv_pcm_adjust_volume(data.data(), 3, 0.0f) == -1 && data == input, "odd length");
    expect(mssv_pcm_adjust_volume(data.data(), MSSV_PCM_MAX_BYTES + 2u, 1.0f) == -1, "oversize");
    expect(mssv_pcm_adjust_volume(nullptr, 2, 1.0f) == -1, "null");
    expect(mssv_pcm_adjust_volume(nullptr, 0, 1.0f) == 0, "empty");
}

void stereo_cases()
{
    std::array<uint8_t, 10> data{0x00,0x80, 0xff,0x7f, 0xaa,0xaa, 0xaa,0xaa, 0xbb,0xcc};
    const auto input = data;
    expect(mssv_pcm_mono_to_stereo(data.data(), 4, 7) == -1 && data == input, "short capacity");
    expect(mssv_pcm_mono_to_stereo(data.data(), 3, data.size()) == -1 && data == input, "odd input");
    expect(mssv_pcm_mono_to_stereo(data.data(), 4, MSSV_PCM_MAX_BYTES + 1u) == -1 && data == input, "oversize capacity");
    expect(mssv_pcm_mono_to_stereo(data.data(), 4, data.size()) == 0 &&
        data == std::array<uint8_t,10>{0x00,0x80, 0x00,0x80, 0xff,0x7f, 0xff,0x7f, 0xbb,0xcc}, "stereo and canary");
    expect(mssv_pcm_mono_to_stereo(nullptr, 0, 0) == 0, "empty");
    expect(mssv_pcm_mono_to_stereo(nullptr, 0, 2) == -1, "invalid capacity with null");
}

void parallel_cases()
{
    std::array<bool, 8> results{};
    std::vector<std::jthread> threads;
    for (std::size_t n = 0; n < results.size(); ++n) {
        threads.emplace_back([&, n] {
            std::array<uint8_t, 4> pcm{0x00,0x40,0x00,0x00};
            results[n] = mssv_pcm_adjust_volume(pcm.data(), 2, 0.5f) == 0 &&
                mssv_pcm_mono_to_stereo(pcm.data(), 2, pcm.size()) == 0 &&
                pcm == std::array<uint8_t,4>{0x00,0x20,0x00,0x20};
        });
    }
    threads.clear();
    for (bool result : results) { expect(result, "parallel independent buffers"); }
}
} // namespace

int main()
{
    try {
        expect(mssv_pcm_abi_version() == MSSV_PCM_ABI_VERSION, "PCM ABI");
        volume_cases();
        stereo_cases();
        parallel_cases();
        std::cout << "mssv PCM ABI tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
