// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace mssv {
// A failed read consumes no input. The managed Int24Be is unsigned in
// practice (zero-extended into Int32); preserve that behavior.
class AudioTagReaderBE {
    std::span<const std::byte> remaining_;
public:
    explicit AudioTagReaderBE(std::span<const std::byte> bytes):remaining_(bytes){}
    [[nodiscard]] std::span<const std::byte> remaining()const noexcept{return remaining_;}
    [[nodiscard]] std::optional<std::span<const std::byte>> take(std::size_t n) noexcept {
        if(n>remaining_.size())return {};
        auto out=remaining_.first(n);remaining_=remaining_.subspan(n);return out;
    }
    [[nodiscard]] std::optional<std::uint64_t> unsigned_be(unsigned n) noexcept {
        if(n==0||n>8)return {};
        auto bytes=take(n);if(!bytes)return {};
        std::uint64_t v=0;
        for(auto b:*bytes)v=(v<<8)|std::to_integer<unsigned>(b);
        return v;
    }
    [[nodiscard]] std::optional<std::int16_t> i16() noexcept {
        auto n=unsigned_be(2);if(!n)return {};return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(*n));
    }
    [[nodiscard]] std::optional<std::int32_t> i24() noexcept {
        auto n=unsigned_be(3);if(!n)return {};return static_cast<std::int32_t>(*n);
    }
    [[nodiscard]] std::optional<std::int32_t> i32() noexcept {
        auto n=unsigned_be(4);if(!n)return {};return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(*n));
    }
    [[nodiscard]] std::optional<std::int64_t> i64() noexcept {
        auto n=unsigned_be(8);if(!n)return {};return std::bit_cast<std::int64_t>(*n);
    }
    [[nodiscard]] std::optional<std::uint32_t> syncsafe() noexcept {
        if(remaining_.size()<4)return {};
        std::uint32_t v=0;
        for(auto b:remaining_.first(4)){
            auto n=std::to_integer<unsigned>(b);if(n&128)return {};
            v=(v<<7)|n;
        }
        remaining_=remaining_.subspan(4);return v;
    }
};
struct NativeAudioTag {
    std::optional<std::u16string> title;
    std::optional<std::vector<std::byte>> picture;
};
namespace audio_tag_detail {
inline unsigned byte(std::byte v)noexcept{return std::to_integer<unsigned>(v);}
inline std::string_view chars(std::span<const std::byte> s)noexcept{
    return s.empty()?std::string_view{}:std::string_view(reinterpret_cast<const char*>(s.data()),s.size());
}
inline std::optional<std::u16string> decode(unsigned encoding,std::span<const std::byte> bytes){
    std::u16string result;
    if(encoding==0){
        result.reserve(bytes.size());for(auto b:bytes)result.push_back(static_cast<char16_t>(byte(b)));
    }else if(encoding==3){
        auto decoded=native_utf8_to_utf16(chars(bytes));if(!decoded)return {};result=std::move(*decoded);
    }else if(encoding==1||encoding==2){
        bool be=encoding==2;
        if(encoding==1&&bytes.size()>=2){
            if(byte(bytes[0])==0xfe&&byte(bytes[1])==0xff){be=true;bytes=bytes.subspan(2);}
            else if(byte(bytes[0])==0xff&&byte(bytes[1])==0xfe)bytes=bytes.subspan(2);
        }
        if(bytes.size()%2)return {};
        result.reserve(bytes.size()/2);
        for(std::size_t i=0;i<bytes.size();i+=2)
            result.push_back(static_cast<char16_t>(be?(byte(bytes[i])<<8)|byte(bytes[i+1]):byte(bytes[i])|(byte(bytes[i+1])<<8)));
        if(!native_utf16_to_utf8(result))return {};
    }else return {};
    while(!result.empty()&&result.back()==u'\0')result.pop_back();
    return result;
}
inline std::optional<std::size_t> terminated(std::span<const std::byte> bytes,unsigned encoding){
    if(encoding>3)return {};
    const std::size_t width=encoding==1||encoding==2?2:1;
    for(std::size_t i=0;i+width<=bytes.size();i+=width)
        if(bytes[i]==std::byte{}&&(width==1||bytes[i+1]==std::byte{}))return i+width;
    return {};
}
}
// Parses a bounded tag at the supplied position, not an arbitrary media
// stream. Caller owns the descriptor and selects start/end positions.
// Compression, unsynchronisation, extended headers and encrypted/grouped
// frames are rejected instead of silently interpreting transformed bytes.
inline std::optional<NativeAudioTag> native_read_audio_tag(std::span<const std::byte> bytes){
    using namespace audio_tag_detail;
    constexpr std::size_t max_tag=10'000'000,max_image=8*1024*1024,max_title_bytes=65536;
    if(bytes.size()<3)return {};
    auto tag=chars(bytes.first(3));bytes=bytes.subspan(3);
    NativeAudioTag result;
    if(tag=="TAG"){
        auto title=bytes.first(std::min<std::size_t>(30,bytes.size()));
        result.title.emplace();
        for(auto b:title)result.title->push_back(static_cast<char16_t>(byte(b)<128?byte(b):'?'));
        while(!result.title->empty()&&result.title->back()==u'\0')result.title->pop_back();
        return result;
    }
    if(tag!="ID3"||bytes.size()<7)return {};
    const unsigned version=byte(bytes[0]),flags=byte(bytes[2]);
    if(version<2||version>4||flags!=0)return {};
    AudioTagReaderBE header(bytes.subspan(3));
    auto size=header.syncsafe();if(!size||*size>max_tag)return {};
    auto data=header.take(*size);if(!data)return {};
    AudioTagReaderBE frames(*data);
    while(!frames.remaining().empty()){
        const auto tail=frames.remaining();
        if(tail[0]==std::byte{}){
            if(!std::all_of(tail.begin(),tail.end(),[](auto b){return b==std::byte{};}))return {};
            break;
        }
        auto id=frames.take(version==2?3:4);if(!id)return {};
        const auto name=chars(*id);
        std::optional<std::uint64_t> count;
        if(version==4){auto n=frames.syncsafe();if(n)count=*n;}
        else count=frames.unsigned_be(version==2?3:4);
        if(!count||!*count||*count>max_tag)return {};
        if(version!=2){
            auto f=frames.unsigned_be(2);
            if(!f||(*f&0xff)!=0)return {};
        }
        auto frame=frames.take(static_cast<std::size_t>(*count));if(!frame)return {};
        if(name=="TT2"||name=="TIT2"){
            if(frame->empty()||frame->size()>max_title_bytes)return {};
            auto text=decode(byte((*frame)[0]),frame->subspan(1));if(!text)return {};
            result.title=std::move(*text);
        }else if(name=="PIC"||name=="APIC"||name==std::string_view("PIC\0",4)){
            if(frame->empty())return {};
            const auto encoding=byte((*frame)[0]);
            auto rest=frame->subspan(1);
            if(version==2){
                if(rest.size()<4)return {};
                rest=rest.subspan(3);
            }else{
                auto mime=terminated(rest,0);if(!mime)return {};
                rest=rest.subspan(*mime);
            }
            if(rest.empty())return {};
            rest=rest.subspan(1); // picture type
            auto desc=terminated(rest,encoding);if(!desc)return {};
            rest=rest.subspan(*desc);
            if(rest.size()>max_image)return {};
            result.picture.emplace(rest.begin(),rest.end());
        }
    }
    return result;
}
}
