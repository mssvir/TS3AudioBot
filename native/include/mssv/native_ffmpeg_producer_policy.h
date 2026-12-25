// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_ffmpeg_arguments.h"
#include "mssv/stream_generation.h"
#include <limits>
namespace mssv::audio {
// Pure producer policy for the reactor owner. HTTP, process ownership
// and generation-safe publication remain explicit owner responsibilities.
class FfmpegProducerPolicy {
public:
    enum class Kind {url,hls,icy};
    enum class End {ignore,reconnect,finished};
    struct Track {
        std::string url;
        Kind kind;
        std::uint64_t position_ms=0;
        std::optional<std::uint64_t> duration_ms;
        bool tried_reconnect=false;
        bool position_jump=false;
        std::uint64_t last_reported_ms=0;
    };
    static Kind classify(std::string_view url,bool icy)noexcept{
        return icy?Kind::icy:ffmpeg_is_hls(url)?Kind::hls:Kind::url;
    }
    static bool seekable(const Track& t)noexcept{return t.kind!=Kind::icy&&!t.url.empty();}
    static void observe_position(Track& t,std::uint64_t position)noexcept{
        if(t.kind==Kind::hls){
            if(t.last_reported_ms>position&&t.last_reported_ms-position>500)t.position_jump=true;
            if(position>t.last_reported_ms&&position-t.last_reported_ms>1000)t.last_reported_ms=position;
        }
        t.position_ms=position;
    }
    static void received_pcm(Track& t)noexcept{t.tried_reconnect=false;}
    static End empty(const Track& t,bool current,bool exit_confirmed)noexcept{
        if(!current||!exit_confirmed)return End::ignore;
        if(!t.tried_reconnect&&(t.kind==Kind::icy||
            (t.kind==Kind::url&&t.duration_ms&&*t.duration_ms>t.position_ms&&
                *t.duration_ms-t.position_ms>10000)))return End::reconnect;
        return End::finished;
    }
    static std::optional<FfmpegArgs> arguments(const Track& t,std::string_view cookie={},
        std::span<const std::string> administrator_options={}){
        if(t.position_ms>static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))return {};
        if(t.kind==Kind::icy)return ffmpeg_icy_args();
        auto offset=static_cast<std::int64_t>(t.position_ms);
        if(t.kind==Kind::hls)return ffmpeg_hls_args(t.url,offset,cookie,administrator_options);
        return ffmpeg_url_args(t.url,offset);
    }
};
}
