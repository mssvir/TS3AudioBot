// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of YoutubeDlHelper format selection, models and argument construction.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_resource_playlist.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace mssv {
enum class NativeYoutubeLoaderPriority { internal, youtube_dl };
enum class NativeYoutubePlaybackMode { hls_streaming,direct_download,automatic };
enum class NativeVideoCodec { unknown,mp4,m4a,webm,flv,three_gp };
struct NativeVideoData {
    ResourceText link,quality_description;
    NativeVideoCodec codec=NativeVideoCodec::unknown;
    bool audio_only=false,video_only=false;
};
struct NativeYtdlFormat {
    std::optional<ResourceText> vcodec,acodec,format,format_id,url,ext;
    std::optional<float> abr,asr,tbr;
    std::optional<std::int32_t> width,height;
};
struct NativeYtdlDump {
    std::optional<ResourceText> extractor,extractor_key,title,track,artist,id;
    float duration=0;
    std::optional<std::vector<NativeYtdlFormat>> formats,requested_formats;
    [[nodiscard]] std::optional<ResourceText> auto_title()const{return track?track:title;}
};
struct NativeYtdlPlaylistEntry { std::optional<ResourceText> title,id; };
struct NativeYtdlPlaylistDump {
    std::optional<ResourceText> extractor,extractor_key,id,title;
    std::optional<std::vector<NativeYtdlPlaylistEntry>> entries;
};
[[nodiscard]] inline bool native_is_hls_manifest(std::u16string_view url)noexcept{
    return url.find(u"manifest.googlevideo.com")!=url.npos||
        url.find(u".m3u8")!=url.npos||url.find(u"hls_playlist")!=url.npos;
}
[[nodiscard]] inline int native_codec_quality(const std::optional<ResourceText>& codec)noexcept{
    if(!codec)return 0;
    if(codec->find(u"mp4a.40.2")!=codec->npos||codec->find(u"opus")!=codec->npos)return 3;
    if(codec->find(u"mp4a.40.5")!=codec->npos)return 2;
    return 1;
}
[[nodiscard]] inline bool native_audio_only(const NativeYtdlFormat& f)noexcept{return f.vcodec==u"none";}
[[nodiscard]] inline std::int64_t native_video_resolution(const NativeYtdlFormat& f)noexcept{
    if(native_audio_only(f))return 0;
    return static_cast<std::int64_t>(std::max(0,f.width.value_or(0)))*std::max(0,f.height.value_or(0));
}
[[nodiscard]] inline bool native_usable_format(const NativeYtdlFormat& f)noexcept{
    return f.acodec!=u"none"&&f.url&&!f.url->empty()&&f.url->find(u'\0')==f.url->npos&&
        (!f.abr||(std::isfinite(*f.abr)&&*f.abr>=0));
}
// A returned pointer borrows the caller's immutable format array. Invalid
// URL/bitrate rows are excluded rather than selecting an unusable result.
[[nodiscard]] inline const NativeYtdlFormat* native_filter_best(std::span<const NativeYtdlFormat> formats)noexcept{
    const NativeYtdlFormat* best=nullptr;
    for(const auto& f:formats){
        if(!native_usable_format(f))continue;
        if(!best||(f.abr&&best->abr&&(*f.abr>*best->abr||
            (native_audio_only(f)&&*f.abr>=*best->abr))))best=&f;
    }
    return best;
}
template<class Admit>
[[nodiscard]] inline const NativeYtdlFormat* native_filter_best_enhanced(std::span<const NativeYtdlFormat> formats,Admit&& admit){
    const NativeYtdlFormat* best=nullptr;
    // Direct URLs outrank HLS; direct audio-only outranks combined direct.
    // Remaining ordering follows the managed stable sort.
    auto rank=[](const NativeYtdlFormat& f){
        const bool direct=!native_is_hls_manifest(*f.url),audio=native_audio_only(f);
        return std::tuple{direct,direct&&audio,native_codec_quality(f.acodec),audio,
            -native_video_resolution(f),f.abr.value_or(0)};
    };
    for(const auto& f:formats)
        if(native_usable_format(f)&&admit(f)&&(!best||rank(f)>rank(*best)))best=&f;
    return best;
}
[[nodiscard]] inline const NativeYtdlFormat* native_filter_best_enhanced(std::span<const NativeYtdlFormat> formats)noexcept{
    return native_filter_best_enhanced(formats,[](const auto&)noexcept{return true;});
}
[[nodiscard]] inline NativeSongInfo native_ytdl_song_info(const NativeYtdlDump& d){
    NativeSongInfo result{d.title,d.track,d.artist,{}};
    constexpr long double max_ticks=static_cast<long double>(std::numeric_limits<std::int64_t>::max());
    const auto ticks=static_cast<long double>(d.duration)*10000000.L;
    // Use a conservative finite duration range; avoid float-to-int overflow.
    if(std::isfinite(d.duration)&&ticks>=0&&ticks<max_ticks)
        result.length=ResourceTicks(static_cast<std::int64_t>(ticks));
    return result;
}
enum class NativeYtdlOperation { single,playlist,search,download };
struct NativeYtdlSettings {
    std::string executable;
    std::optional<std::string> cookies,extractor_args,js_runtime;
    // All values are admitted administrator configuration, never user options.
};
struct NativeYtdlInvocation { std::string executable; std::vector<std::string> arguments; };
// Produce argv only. The caller must enforce trusted executable/file custody,
// cancellation, bounded process output, scratch ownership and network policy.
// No shell expansion, implicit PATH discovery or logging of sensitive args.
[[nodiscard]] inline std::optional<NativeYtdlInvocation> native_ytdl_invocation(
    const NativeYtdlSettings& s,NativeYtdlOperation op,std::string_view target,
    std::optional<std::string_view> output={}){
    auto valid=[](std::string_view x){return !x.empty()&&x.size()<=16384&&x.find('\0')==x.npos;};
    if(!valid(s.executable)||s.executable.front()!='/'||!valid(target))return {};
    if(op==NativeYtdlOperation::download&&(!output||!valid(*output)||output->front()!='/'))return {};
    if(op!=NativeYtdlOperation::download&&output)return {};
    NativeYtdlInvocation result{s.executable,{"--ignore-config","--no-warnings"}};
    auto& args=result.arguments;
    switch(op){
        case NativeYtdlOperation::single:args.insert(args.end(),{"--no-playlist","--dump-json","--id"});break;
        case NativeYtdlOperation::playlist:args.insert(args.end(),{"--yes-playlist","--flat-playlist","--dump-single-json","--id"});break;
        case NativeYtdlOperation::search:args.insert(args.end(),{"--flat-playlist","--dump-single-json"});break;
        case NativeYtdlOperation::download:args.insert(args.end(),{"--no-playlist","-f","bestaudio","-o",std::string(*output)});break;
        default:return {};
    }
    auto option=[&](const char* flag,const std::optional<std::string>& value){
        if(!value)return true;
        if(!valid(*value))return false;
        args.emplace_back(flag);args.push_back(*value);return true;
    };
    if(!option("--cookies",s.cookies)||!option("--extractor-args",s.extractor_args)||!option("--js-runtime",s.js_runtime))return {};
    args.emplace_back("--");
    args.emplace_back(op==NativeYtdlOperation::search?"ytsearch10:"+std::string(target):std::string(target));
    return result;
}
} // namespace mssv
