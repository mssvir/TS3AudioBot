// Licensed under the Open Software License v. 3.0.
// Level 1 decoder based on TSLib/Full/QuickerLz.cs.
#ifndef MSSV_TS_QUICKLZ_H
#define MSSV_TS_QUICKLZ_H
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace mssv::ts {
class QuickLzDecoder final {
public:
    static constexpr std::size_t max_decompressed = 1024u * 1024u;
    enum class Status { ok, invalid, unsupported, insufficient_space };
    struct Result { Status status; std::size_t size = 0; };

    // Caller owns nonoverlapping input/output. No allocation; scratch is
    // per invocation. On invalid compressed data the output may be partly
    // modified; caller must never expose it unless status == ok.
    [[nodiscard]] static Result decode(std::span<const std::uint8_t> input,
                                       std::span<std::uint8_t> output) noexcept
    {
        if (input.empty()) return {Status::invalid};
        const auto flags = input[0];
        if (((flags >> 2) & 3u) != 1) return {Status::unsupported};
        const std::size_t header = (flags & 2u) ? 9 : 3;
        if (input.size() < header) return {Status::invalid};
        const auto compressed_size = header == 9 ? le32(input.data()+1) : input[1];
        const auto size = static_cast<std::size_t>(header == 9 ? le32(input.data()+5) : input[2]);
        if (compressed_size != input.size() || size >= max_decompressed)
            return {Status::invalid};
        if (output.size() < size) return {Status::insufficient_space,size};
        if (!(flags & 1u)) {
            if (input.size() - header != size) return {Status::invalid};
            std::copy(input.begin()+header,input.end(),output.begin());
            return {Status::ok,size};
        }

        std::array<std::uint32_t,4096> table{};
        std::uint32_t control=1;
        std::size_t src=header,dst=0,next_hashed=0;
        const auto available = [&](std::size_t n) { return n <= input.size()-src; };
        const auto update = [&](std::size_t end) {
            for (auto i=next_hashed;i<end;++i)
                table[hash(output.data()+i)]=static_cast<std::uint32_t>(i);
        };
        // Even a compressed zero-length input has the final control word.
        do {
            if (control==1) {
                if (!available(4)) return {Status::invalid};
                control=le32(input.data()+src);
                src+=4;
                if (!(control & 0x80000000u)) return {Status::invalid};
            }
            if (dst==size) break;
            const bool match=(control&1u)!=0;
            control>>=1;
            if (match) {
                if (!available(2)) return {Status::invalid};
                const unsigned token=static_cast<unsigned>(input[src]) |
                    (static_cast<unsigned>(input[src+1])<<8);
                src+=2;
                std::size_t length=token&15u;
                if (length==0) {
                    if (!available(1)) return {Status::invalid};
                    length=input[src++];
                } else length+=2;
                const auto offset=static_cast<std::size_t>(table[token>>4]);
                if (length<3 || length>size-dst || offset>=dst ||
                    dst>= (size>10 ? size-10 : 0)) return {Status::invalid};
                const auto start=dst;
                for (std::size_t i=0;i<length;++i) output[dst++]=output[offset+i];
                update(start+1);
                next_hashed=dst;
            } else {
                if (!available(1)) return {Status::invalid};
                output[dst++]=input[src++];
                // Managed tail stops hashing within the last ten bytes.
                const auto tail_start=size>10 ? size-10 : 0;
                if (dst-1<tail_start) {
                    const auto end=dst>2 ? dst-2 : 0;
                    update(end);
                    next_hashed=std::max(next_hashed,end);
                }
            }
        } while (dst<size);
        if (src!=input.size()) return {Status::invalid};
        return {Status::ok,size};
    }
private:
    static constexpr std::uint32_t le32(const std::uint8_t* p) noexcept
    {
        return static_cast<std::uint32_t>(p[0]) |
            (static_cast<std::uint32_t>(p[1])<<8) |
            (static_cast<std::uint32_t>(p[2])<<16) |
            (static_cast<std::uint32_t>(p[3])<<24);
    }
    static constexpr std::size_t hash(const std::uint8_t* p) noexcept
    {
        const auto value=static_cast<unsigned>(p[0]) |
            (static_cast<unsigned>(p[1])<<8) | (static_cast<unsigned>(p[2])<<16);
        return ((value>>12)^value)&0xfffu;
    }
};
} // namespace mssv::ts
#endif
