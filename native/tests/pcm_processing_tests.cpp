#include "mssv/pcm_processing.h"
#include "mssv/pcm_client_mixer.h"
#include "mssv/pcm_frame.h"

#include <algorithm>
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

void volume_vector_and_tail_cases()
{
    constexpr uint32_t samples = 65536u;
    constexpr uint32_t prefix = 3u;
    constexpr uint32_t length = samples * 2u + 6u;
    std::vector<uint8_t> input(prefix + length + 9u, 0x5a);
    for (uint32_t index = 0; index < length / 2u; ++index) {
        const auto bits = static_cast<uint16_t>(index + 0x8000u);
        input[prefix + index * 2u] = static_cast<uint8_t>(bits);
        input[prefix + index * 2u + 1u] = static_cast<uint8_t>(bits >> 8u);
    }
    for (const float gain : {0.00001f, 0.1f, 0.33333334f, 0.5f, 0.99999f,
                             1.00001f, 1.5f, 2.0f, 8.0f, std::numeric_limits<float>::max()}) {
        auto expected = input;
        for (uint32_t index = 0; index < length / 2u; ++index) {
            const auto sample = static_cast<int32_t>(index % samples) - 32768;
            const auto clipped = std::clamp(static_cast<float>(sample) * gain, -32768.0f, 32767.0f);
            const auto bits = static_cast<uint16_t>(static_cast<int32_t>(clipped));
            expected[prefix + index * 2u] = static_cast<uint8_t>(bits);
            expected[prefix + index * 2u + 1u] = static_cast<uint8_t>(bits >> 8u);
        }
        auto actual = input;
        expect(mssv_pcm_adjust_volume(actual.data() + prefix, length, gain) == 0 && actual == expected,
               "all signed samples, unaligned vector, scalar tail and adjacent canaries");
    }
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

    // Managed NativePcmParityTests sizes with independent byte reference and
    // canary. Seeded deterministic source bytes need not duplicate .NET RNG.
    for(uint32_t samples:{1u,960u,65536u}){
        std::vector<uint8_t> actual(samples*4u+2u,0xa5),expected=actual;
        for(uint32_t i=0;i<samples;++i){
            const auto v=static_cast<uint16_t>(i*7919u+1234u);
            actual[i*2u]=static_cast<uint8_t>(v);
            actual[i*2u+1u]=static_cast<uint8_t>(v>>8u);
            expected[i*4u]=expected[i*4u+2u]=static_cast<uint8_t>(v);
            expected[i*4u+1u]=expected[i*4u+3u]=static_cast<uint8_t>(v>>8u);
        }
        expect(mssv_pcm_mono_to_stereo(actual.data(),samples*2u,static_cast<uint32_t>(actual.size()))==0&&actual==expected,
            "managed stereo sizes and canary");
    }

    expect(mssv_pcm_mono_to_stereo(nullptr, 0, 0) == 0, "empty");
    expect(mssv_pcm_mono_to_stereo(nullptr, 0, 2) == -1, "invalid capacity with null");
}


void mixer_cases()
{
    using Mixer=mssv::PcmClientMixer<3,2>;
    using I=Mixer::Input;
    Mixer mixer;
    const std::array<uint8_t,4> positive{0x30,0x75,0xd0,0x8a}; // +30000,-30000
    const std::array<uint8_t,4> negative{0xd0,0x8a,0x30,0x75};
    std::array<uint8_t,8> out{};out.fill(0x5a);
    expect(mixer.pull(out)==0&&out[0]==0x5a,"empty mixer");
    expect(mixer.push(1,positive)==I::accepted&&mixer.push(2,positive)==I::accepted&&
        mixer.push(3,negative)==I::accepted,"three senders");
    expect(mixer.push(4,positive)==I::capacity&&mixer.size()==3,"bounded senders");
    expect(mixer.pull(out)==4&&std::equal(positive.begin(),positive.end(),out.begin())&&out[4]==0x5a,
        "sum before clipping");
    expect(mixer.push(1,positive)==I::accepted&&mixer.push(2,positive)==I::accepted&&
        mixer.pull(out)==4&&out[0]==0xff&&out[1]==0x7f&&out[2]==0&&out[3]==0x80,"saturate both signs");
    expect(mixer.push(1,positive)==I::accepted&&mixer.push(1,negative)==I::accepted&&
        mixer.push(1,positive)==I::full,"whole frame backpressure");
    expect(mixer.pull(std::span{out}.first(4))==4&&std::equal(positive.begin(),positive.end(),out.begin())&&
        mixer.push(1,positive)==I::accepted,"ring reuse");
    expect(!mixer.pull(std::span{out}.first(3))&&mixer.pull(out)==8&&
        std::equal(negative.begin(),negative.end(),out.begin())&&
        std::equal(positive.begin(),positive.end(),out.begin()+4),"wrap and atomic invalid pull");
    expect(mixer.push(1,std::span{positive}.first(3))==I::invalid&&mixer.remove(1)&&!mixer.remove(1)&&
        mixer.push(4,positive)==I::accepted,"remove and reuse");
    mixer.reset();expect(mixer.size()==0&&mixer.pull(out)==0,"reset");
}

void frame_processing()
{
    mssv::PcmFrame mono(1);
    std::array<std::uint8_t,1920> input{};
    for(std::size_t i=0;i<input.size();i+=2){input[i]=0;input[i+1]=0x40;}
    expect(mono.append(std::span{input}.first(1))==1&&mono.mutable_view().empty(),"partial gain hidden");
    expect(mono.append(std::span{input}.subspan(1))==1919,"complete mono frame");
    auto ready=mono.mutable_view();
    expect(mssv_pcm_adjust_volume(ready.data(),ready.size(),0.5f)==0,"gain complete frame");
    std::array<std::uint8_t,3840> stereo{};
    std::copy(ready.begin(),ready.end(),stereo.begin());
    expect(mssv_pcm_mono_to_stereo(stereo.data(),ready.size(),stereo.size())==0,"mono to stereo frame");
    for(std::size_t i=0;i<stereo.size();i+=4)
        expect(stereo[i]==0&&stereo[i+1]==0x20&&stereo[i+2]==0&&stereo[i+3]==0x20,"stereo frame exact samples");
    expect(mono.discard()==1920&&mono.pending()==0,"frame consumed");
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
        volume_vector_and_tail_cases();
        stereo_cases();
        mixer_cases();
        frame_processing();
        parallel_cases();
        std::cout << "mssv PCM ABI tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
