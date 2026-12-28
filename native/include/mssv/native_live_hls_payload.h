// Licensed under OSL-3.0. R125 incremental HLS segment custody.
// Worker-local unpublished memfd; no full media-body heap copy.
#pragma once
#include "mssv/native_remote_media.h"
#include <array>
#include <span>

namespace mssv::audio {
class NativeLiveHlsPayload final {
public:
    using Clock=NativeRemoteMedia::Clock;
    using E=NativeWebError;
    enum class Kind {mpeg_ts,mp4_init,mp4_fragment};
    static constexpr std::size_t segment_cap=1024*1024,init_cap=512*1024,max_boxes=128;
    struct Result {
        FfmpegDescriptor input{};
        Kind kind;
        std::size_t bytes=0;
        E error=E::invalid;
        [[nodiscard]] bool ok()const noexcept{return input&&error==E::none;}
    };
    explicit NativeLiveHlsPayload(Kind kind)noexcept:kind_(kind)
    {
        if(kind!=Kind::mpeg_ts&&kind!=Kind::mp4_init&&kind!=Kind::mp4_fragment){error_=E::invalid;return;}
        scratch_=FfmpegDescriptor(static_cast<int>(syscall(SYS_memfd_create,"mssv-live-hls",
            MFD_CLOEXEC|MFD_ALLOW_SEALING)));
        if(!scratch_)error_=E::network;
    }
    NativeLiveHlsPayload(const NativeLiveHlsPayload&)=delete;
    NativeLiveHlsPayload& operator=(const NativeLiveHlsPayload&)=delete;
    [[nodiscard]] E error()const noexcept{return error_;}
    [[nodiscard]] std::size_t size()const noexcept{return size_;}
    [[nodiscard]] std::size_t cap()const noexcept{return kind_==Kind::mp4_init?init_cap:segment_cap;}

    // All callback bytes are either consumed in full into private storage
    // or the unpublished object is destroyed. No partial data is exposed.
    [[nodiscard]] bool append(std::span<const char> bytes,std::stop_token stop,Clock::time_point deadline)noexcept
    {
        if(finished_||error_!=E::none)return false;
        if(!check(stop,deadline))return false;
        if(bytes.size()>cap()-size_)return fail(E::too_large);
        if(kind_==Kind::mpeg_ts){
            // Carry packet alignment across arbitrary HTTP callback chunks.
            const auto first=(188-size_%188)%188;
            for(std::size_t i=first;i<bytes.size();i+=188)
                if(static_cast<unsigned char>(bytes[i])!=0x47)return fail(E::invalid);
        }
        std::size_t offset=0;
        while(offset<bytes.size()){
            if(!check(stop,deadline))return false;
            const auto n=::write(scratch_.get(),bytes.data()+offset,bytes.size()-offset);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return fail(E::network);
            offset+=static_cast<std::size_t>(n);
        }
        size_+=bytes.size();
        return true;
    }

    // Only call after a successful complete HTTP 200 response. Validate
    // MIME and bounded container structure, then publish a sealed read-only
    // descriptor at offset zero. An MP4 fragment is NOT a standalone file.
    [[nodiscard]] Result finish(std::string_view mime,std::stop_token stop,Clock::time_point deadline)
    {
        if(finished_)return {FfmpegDescriptor{},kind_,0,E::invalid};
        if(error_!=E::none||!check(stop,deadline))return result_error();
        mime=mime.substr(0,mime.find(';'));
        const bool valid=kind_==Kind::mpeg_ts?
            (equal(mime,"video/mp2t")||equal(mime,"audio/mp2t"))&&size_&&size_%188==0:
            (equal(mime,"video/mp4")||equal(mime,"audio/mp4")||equal(mime,"application/mp4")||
                (kind_==Kind::mp4_fragment&&(equal(mime,"video/iso.segment")||equal(mime,"audio/iso.segment"))))&&
            mp4_boxes(stop,deadline);
        if(!valid){if(error_==E::none)(void)fail(E::invalid);return result_error();}
        finished_=true;
        auto sealed=NativeRemoteMedia::seal_descriptor(std::move(scratch_),
            kind_==Kind::mpeg_ts?FfmpegFileFormat::mpegts:FfmpegFileFormat::m4a,stop,deadline);
        if(!sealed.ok()){error_=sealed.error;size_=0;return result_error();}
        return {std::move(sealed.input),kind_,size_,E::none};
    }
private:
    bool check(std::stop_token stop,Clock::time_point deadline)noexcept
    {
        if(stop.stop_requested())return fail(E::cancelled);
        if(Clock::now()>=deadline)return fail(E::timeout);
        return true;
    }
    bool fail(E e)noexcept
    {
        error_=e;scratch_.reset();size_=0;return false;
    }
    Result result_error()const noexcept{return {FfmpegDescriptor{},kind_,0,error_};}
    static bool equal(std::string_view a,std::string_view b)noexcept
    {
        return std::ranges::equal(a,b,[](unsigned char x,unsigned char y){
            return (x>='A'&&x<='Z'?x+32:x)==y;
        });
    }
    static std::uint64_t be(std::span<const unsigned char> bytes)noexcept
    {
        std::uint64_t n=0;
        for(auto b:bytes)n=(n<<8)|b;
        return n;
    }
    bool read_at(std::span<unsigned char> data,std::size_t offset,std::stop_token stop,Clock::time_point deadline)noexcept
    {
        if(offset>size_||data.size()>size_-offset)return false;
        std::size_t got=0;
        while(got<data.size()){
            if(!check(stop,deadline))return false;
            const auto n=::pread(scratch_.get(),data.data()+got,data.size()-got,static_cast<off_t>(offset+got));
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return fail(E::network);
            got+=static_cast<std::size_t>(n);
        }
        return true;
    }
    // Shallow ISO-BMFF top-level envelope admission, not full codec,
    // encryption or nested sample-table validation. The downstream
    // demuxer remains responsible for complete decoding and sandboxing.
    bool mp4_boxes(std::stop_token stop,Clock::time_point deadline)noexcept
    {
        std::size_t offset=0,count=0,pairs=0;
        bool ftyp=false,moov=false,pending_mdat=false;
        while(offset<size_){
            if(++count>max_boxes)return false;
            std::array<unsigned char,16> header{};
            if(!read_at(std::span(header).first(8),offset,stop,deadline))return false;
            auto n=be(std::span(header).first(4));
            const std::string_view type(reinterpret_cast<const char*>(header.data()+4),4);
            std::size_t header_size=8;
            if(n==1){
                if(!read_at(std::span(header).subspan(8),offset+8,stop,deadline))return false;
                n=be(std::span(header).subspan(8));header_size=16;
            }
            // Size zero (extends to EOF), overlong and truncated boxes
            // are rejected in this conservative streaming profile.
            if(n<header_size||n>size_-offset)return false;
            const auto payload=n-header_size;
            if(kind_==Kind::mp4_init){
                if(type=="ftyp"){
                    if(count!=1||ftyp||payload<8)return false;
                    ftyp=true;
                }else if(type=="moov"){
                    if(!ftyp||moov||!payload)return false;
                    moov=true;
                }else if(type!="free"||!ftyp)return false;
            }else{
                if(type=="moof"){
                    if(pending_mdat||!payload)return false;
                    pending_mdat=true;
                }else if(type=="mdat"){
                    if(!pending_mdat||!payload)return false;
                    pending_mdat=false;++pairs;
                }else if(pending_mdat)return false;
                else if(type=="styp"){
                    if(count!=1||payload<8)return false;
                }else if(type=="sidx"||type=="emsg"||type=="prft"){
                    if(!payload)return false;
                }else if(type!="free")return false;
            }
            offset+=static_cast<std::size_t>(n);
        }
        return kind_==Kind::mp4_init?ftyp&&moov:pairs>0&&!pending_mdat;
    }
    const Kind kind_;
    FfmpegDescriptor scratch_;
    std::size_t size_=0;
    E error_=E::none;
    bool finished_=false;
};
}
