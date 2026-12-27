// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace mssv::audio {
// Literal argv only. Input URL and administrator options require the
// existing resource/endpoint policy before use. Never invoke a shell.
using FfmpegArgs=std::vector<std::string>;
inline bool ffmpeg_valid_arg(std::string_view s)noexcept{
    return s.size()<65536&&s.find('\0')==s.npos;
}
inline bool ffmpeg_valid_argv(std::string_view executable,std::span<const std::string> args)noexcept{
    if(executable.empty()||executable.front()!='/'||args.size()>256||!ffmpeg_valid_arg(executable))return false;
    std::size_t remaining=65536-executable.size()-1;
    for(const auto& arg:args){
        if(!ffmpeg_valid_arg(arg)||arg.size()>=remaining)return false;
        remaining-=arg.size()+1;
    }
    return true;
}
inline std::string ffmpeg_seek(std::int64_t ms){
    // Managed TimeSpan hh component wraps at 24 hours.
    const auto value=static_cast<std::uint64_t>(std::max<std::int64_t>(0,ms));
    char b[16]{};
    std::snprintf(b,sizeof b,"%02u:%02u:%02u.%03u",static_cast<unsigned>(value/3600000%24),
        static_cast<unsigned>(value/60000%60),static_cast<unsigned>(value/1000%60),static_cast<unsigned>(value%1000));
    return b;
}
inline void ffmpeg_pcm_suffix(FfmpegArgs& args){
    args.insert(args.end(),{"-ac","2","-ar","48000","-f","s16le","-acodec","pcm_s16le","pipe:1"});
}
enum class FfmpegFileFormat { wav,mp3,flac,ogg,m4a,webm,mpegts,flv };
// For a single admitted file descriptor, not a path or a playlist. Force
// an audio demuxer and restrict FFmpeg to pipe input and output.
inline constexpr std::int64_t local_seek_max_ms=600'000;
inline std::optional<FfmpegArgs> ffmpeg_file_pipe_args(FfmpegFileFormat format,std::int64_t offset_ms=0){
    if(offset_ms<0||offset_ms>local_seek_max_ms)return {};
    const char* demuxer=nullptr;
    switch(format){
    case FfmpegFileFormat::wav:demuxer="wav";break;
    case FfmpegFileFormat::mp3:demuxer="mp3";break;
    case FfmpegFileFormat::flac:demuxer="flac";break;
    case FfmpegFileFormat::ogg:demuxer="ogg";break;
    case FfmpegFileFormat::m4a:demuxer="mov";break;
    case FfmpegFileFormat::webm:demuxer="matroska";break;
    case FfmpegFileFormat::mpegts:demuxer="mpegts";break;
    case FfmpegFileFormat::flv:demuxer="flv";break;
    }
    if(!demuxer)return {};
    FfmpegArgs args={"-hide_banner","-nostdin","-loglevel","error","-threads","1",
        "-protocol_whitelist","pipe","-f",demuxer,"-i","pipe:0","-map","0:a:0",
        "-vn","-sn","-dn","-threads","1"};
    // stdin is nonseekable. Decode/discard to the requested output time;
    // never permit a path, extra protocol or input-side seek.
    if(offset_ms)args.insert(args.end(),{"-ss",ffmpeg_seek(offset_ms)});
    ffmpeg_pcm_suffix(args);
    return args;
}
// Finite admitted HLS MPEG-TS concatenation only. No HLS demuxer,
// manifest, filesystem path, or network protocol in decoder argv.
inline FfmpegArgs ffmpeg_hls_ts_pipe_args(){
    FfmpegArgs args={"-hide_banner","-nostdin","-loglevel","error","-threads","1",
        "-protocol_whitelist","pipe","-f","mpegts","-i","pipe:0","-map","0:a:0",
        "-vn","-sn","-dn","-threads","1"};
    ffmpeg_pcm_suffix(args);return args;
}
inline std::optional<FfmpegArgs> ffmpeg_url_args(std::string_view url,std::int64_t offset_ms){
    if(url.empty()||!ffmpeg_valid_arg(url))return {};
    FfmpegArgs args;
    if(offset_ms>0)args={"-ss",ffmpeg_seek(offset_ms)};
    args.insert(args.end(),{"-hide_banner","-nostats","-threads","1","-i",std::string(url)});
    ffmpeg_pcm_suffix(args);
    if(offset_ms>0)args.insert(args.end(),{"-ss",ffmpeg_seek(offset_ms)});
    return args;
}
inline FfmpegArgs ffmpeg_icy_args(){return *ffmpeg_url_args("pipe:0",0);}
inline bool ffmpeg_is_hls(std::string_view url)noexcept{
    return url.find("manifest.googlevideo.com")!=url.npos||url.find(".m3u8")!=url.npos||
        url.find("hls_playlist")!=url.npos;
}
// Administrator-only option syntax: double quotes and backslash/quote
// runs. This is not an allowlist of FFmpeg switches.
inline std::optional<FfmpegArgs> ffmpeg_parse_hls_options(std::string_view value){
    FfmpegArgs args;
    if(value.size()>8192||value.find('\0')!=value.npos)return {};
    if(value.find_first_not_of(" \t\r\n")==value.npos)return args;
    if(value.find_first_of("\n\r|;\x60&")!=value.npos||
        value.find("$(")!=value.npos||value.find("\x24{")!=value.npos||value.find("..")!=value.npos)return {};
    std::string token;bool quoted=false,started=false;
    for(std::size_t i=0;i<value.size();){
        auto c=value[i];
        if(!quoted&&(c==' '||c=='\t')){
            if(started){if(args.size()==128)return {};args.push_back(std::move(token));token.clear();started=false;}
            ++i;continue;
        }
        started=true;
        if(c=='\\'){
            auto begin=i;while(i<value.size()&&value[i]=='\\')++i;
            auto n=i-begin;
            if(i<value.size()&&value[i]=='"'){
                token.append(n/2,'\\');if(n%2)token+='"';else quoted=!quoted;++i;
            }else token.append(n,'\\');
        }else{if(c=='"')quoted=!quoted;else token+=c;++i;}
    }
    if(quoted)return {};
    if(started){if(args.size()==128)return {};args.push_back(std::move(token));}
    return args;
}
inline std::optional<FfmpegArgs> ffmpeg_hls_args(std::string_view url,std::int64_t offset_ms,
    std::string_view cookie,std::span<const std::string> administrator_options={}){
    if(url.empty()||!ffmpeg_valid_arg(url)||!ffmpeg_valid_arg(cookie)||administrator_options.size()>128)return {};
    FfmpegArgs args={"-hide_banner","-nostats","-threads","1","-http_persistent","0",
        "-multiple_requests","0","-fflags","+discardcorrupt","-headers",
        "User-Agent: Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36\r\nReferer: https://www.youtube.com/\r\n"};
    if(!cookie.empty())args.insert(args.end(),{"-cookies",std::string(cookie)});
    if(offset_ms<=0)args.insert(args.end(),{"-live_start_index","0"});
    for(const auto& a:administrator_options){if(!ffmpeg_valid_arg(a))return {};args.push_back(a);}
    args.insert(args.end(),{"-i",std::string(url),"-ss",ffmpeg_seek(offset_ms)});
    ffmpeg_pcm_suffix(args);return args;
}
inline std::optional<std::uint32_t> ffmpeg_session_limit(std::optional<std::string_view> value)noexcept{
    if(!value)return 32u;
    if(value->empty())return {};
    std::uint32_t n=0;auto r=std::from_chars(value->data(),value->data()+value->size(),n);
    if(r.ec!=std::errc{}||r.ptr!=value->data()+value->size()||!n||n>256)return {};
    return n;
}
}
