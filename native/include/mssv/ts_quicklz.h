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
// Level-1 encoder matching the existing managed compression strategy.
// Caller owns disjoint buffers; use capacity_for() to preflight storage.
// No allocation, no retained dictionary or cross-message state.
class QuickLzEncoder final {
public:
    using Status = QuickLzDecoder::Status;
    using Result = QuickLzDecoder::Result;
    [[nodiscard]] static constexpr std::size_t capacity_for(std::size_t n) noexcept
    {
        if (n >= QuickLzDecoder::max_decompressed) return 0;
        return n + 9 + 4 * (n / 31 + 1);
    }
    [[nodiscard]] static Result encode(std::span<const std::uint8_t> input,
                                       std::span<std::uint8_t> output) noexcept
    {
        const auto capacity=capacity_for(input.size());
        if (capacity==0) return {Status::invalid};
        if (output.size()<capacity) return {Status::insufficient_space,capacity};
        constexpr std::uint32_t sentinel=0x80000000u;
        const std::size_t header=input.size()<216 ? 3 : 9;
        std::array<std::uint32_t,4096> offsets{}, cache{};
        std::array<bool,4096> seen{};
        std::size_t src=0,dst=header+4,control_pos=header,unmatched=0;
        std::uint32_t control=sentinel;
        const auto begin_control=[&] {
            put32(output.data()+control_pos,(control>>1)|sentinel);
            control_pos=dst;dst+=4;control=sentinel;
        };
        const auto finish_header=[&](bool compressed) {
            output[0]=static_cast<std::uint8_t>(0x44u|(compressed?1u:0u)|(header==9?2u:0u));
            if(header==3){
                output[1]=static_cast<std::uint8_t>(dst);
                output[2]=static_cast<std::uint8_t>(input.size());
            }else{
                put32(output.data()+1,static_cast<std::uint32_t>(dst));
                put32(output.data()+5,static_cast<std::uint32_t>(input.size()));
            }
        };
        const auto limit=input.size()>10 ? input.size()-10 : 0;
        while(src<limit){
            if(control&1u){
                if(src>input.size()/2 && dst>src-src/32){
                    std::copy(input.begin(),input.end(),output.begin()+header);
                    dst=header+input.size();
                    finish_header(false);
                    return {Status::ok,dst};
                }
                begin_control();
            }
            const auto next=read24(input.data()+src);
            const auto h=((next>>12)^next)&0xfffu;
            const auto offset=static_cast<std::size_t>(offsets[h]);
            const auto previous=cache[h];
            cache[h]=next;offsets[h]=static_cast<std::uint32_t>(src);
            // Preserve the actual managed Is6Same predicate, even though
            // it recognizes only a six-zero run, not all repeated bytes.
            const bool zero_run=src>3 && src==offset+1 && unmatched>=3 &&
                std::all_of(input.begin()+src-3,input.begin()+src+3,
                    [](std::uint8_t b){return b==0;});
            if(seen[h] && previous==next && (src-offset>=3 || zero_run)){
                control=(control>>1)|sentinel;
                std::size_t length=3;
                const auto remainder=std::min<std::size_t>(input.size()-4-src,255);
                while(length<remainder && input[offset+length]==input[src+length])++length;
                if(length<18){
                    const auto token=(h<<4)|static_cast<unsigned>(length-2);
                    output[dst++]=static_cast<std::uint8_t>(token);
                    output[dst++]=static_cast<std::uint8_t>(token>>8);
                }else{
                    const auto token=h<<4;
                    output[dst++]=static_cast<std::uint8_t>(token);
                    output[dst++]=static_cast<std::uint8_t>(token>>8);
                    output[dst++]=static_cast<std::uint8_t>(length);
                }
                src+=length;unmatched=0;
            }else{
                ++unmatched;seen[h]=true;
                output[dst++]=input[src++];
                control>>=1;
            }
        }
        while(src<input.size()){
            if(control&1u)begin_control();
            output[dst++]=input[src++];control>>=1;
        }
        while(!(control&1u))control>>=1;
        put32(output.data()+control_pos,(control>>1)|sentinel);
        finish_header(true);
        return {Status::ok,dst};
    }
private:
    static constexpr std::uint32_t read24(const std::uint8_t* p) noexcept
    {
        return static_cast<std::uint32_t>(p[0])|(static_cast<std::uint32_t>(p[1])<<8)|
            (static_cast<std::uint32_t>(p[2])<<16);
    }
    static constexpr void put32(std::uint8_t* p,std::uint32_t v) noexcept
    {
        for(unsigned i=0;i<4;++i)p[i]=static_cast<std::uint8_t>(v>>(8*i));
    }
};

} // namespace mssv::ts
#endif
