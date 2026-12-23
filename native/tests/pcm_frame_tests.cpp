#include "mssv/pcm_frame.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void expect(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

void exercise(unsigned channels)
{
    mssv::PcmFrame frame(channels);
    expect(frame.valid() && frame.frame_bytes() == channels * 1920u, "frame size");
    const auto size = frame.frame_bytes();
    std::vector<std::uint8_t> input(size * 3 + 17);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<std::uint8_t>((i * 37u + i / 13u) & 255u);
    }
    std::size_t offset = 0;
    for (std::size_t n = 0; n < 3; ++n) {
        expect(frame.view().empty() && frame.mutable_view().empty(), "partial frame hidden");
        expect(frame.append(std::span<const std::uint8_t>{input}.subspan(offset, 1)) == 1, "odd fragment");
        ++offset;
        expect(frame.pending() == 1 && !frame.ready(), "partial state");
        expect(frame.append(std::span<const std::uint8_t>{input}.subspan(offset)) == size - 1, "bounded consumption");
        offset += size - 1;
        expect(frame.ready() && frame.view().size() == size, "ready");
        expect(std::equal(frame.view().begin(), frame.view().end(), input.begin() + n * size), "exact order");
        expect(frame.append(std::span<const std::uint8_t>{input}.subspan(offset)) == 0, "backpressure");
        frame.reset();
        expect(frame.pending() == 0 && frame.view().empty(), "clear");
    }
    expect(frame.append(std::span<const std::uint8_t>{input}.subspan(offset)) == 17, "tail retained");
    expect(frame.discard()==17 && frame.discard()==0, "explicit discarded tail count");
    expect(frame.pending() == 0 && frame.view().empty(), "discontinuity drops tail");
    expect(frame.append(std::span<const std::uint8_t>{input}.first(size)) == size, "reuse");
    expect(std::equal(frame.view().begin(), frame.view().end(), input.begin()), "no stale audio");
    auto ready=frame.mutable_view();
    expect(ready.size()==size, "complete processing view");
    ready.back()=0x5a;
    expect(frame.view().back()==0x5a && frame.discard()==size && frame.mutable_view().empty(), "in-place processing and exact discard");
}
}

int main()
{
    try {
        exercise(1);
        exercise(2);
        mssv::PcmFrame invalid(3);
        const std::array<std::uint8_t, 1> byte{1};
        expect(!invalid.valid() && !invalid.ready() && invalid.append(byte) == 0, "invalid channels");
        std::cout << "mssv PCM frame tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
