// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Native API result models. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include "mssv/native_command_dispatcher.h"
#include "mssv/native_resource_playlist.h"
namespace mssv {
inline std::string_view native_command_error_name(NativeCommandError code)noexcept{
    switch(code){
        case NativeCommandError::unknown:return "Unknown";
        case NativeCommandError::internal_error:return "InternalError";
        case NativeCommandError::unauthorized:return "Unauthorized";
        case NativeCommandError::command_error:return "CommandError";
        case NativeCommandError::missing_rights:return "MissingRights";
        case NativeCommandError::ambiguous_call:return "AmbiguousCall";
        case NativeCommandError::missing_parameter:return "MissingParameter";
        case NativeCommandError::no_return_match:return "NoReturnMatch";
        case NativeCommandError::function_not_found:return "FunctionNotFound";
        case NativeCommandError::not_supported:return "NotSupported";
        case NativeCommandError::missing_context:return "MissingContext";
    }return "Unknown";
}
struct NativeApiResult{
    NativeJson value;std::string message;bool empty_body=false;
    [[nodiscard]] std::optional<std::string> serialize()const{
        if(empty_body)return std::string{};
        if(value.value.index()>=1&&value.value.index()<=5)
            return NativeJsonWriter::serialize(NativeJson{NativeJson::Object{{"Value",value}}});
        return NativeJsonWriter::serialize(value);
    }
    [[nodiscard]] static NativeApiResult empty(std::string message){return {{},std::move(message),true};}
    [[nodiscard]] static NativeApiResult error(NativeCommandError code,std::string message,
        std::optional<std::string> help={},std::optional<std::string> link={}){
        NativeJson::Object o{{"ErrorCode",NativeJson{static_cast<std::int64_t>(code)}},
            {"ErrorName",NativeJson{std::string(native_command_error_name(code))}},{"ErrorMessage",NativeJson{message}}};
        if(help)o.emplace("HelpMessage",NativeJson{*help});
        if(link)o.emplace("HelpLink",NativeJson{*link});
        return {NativeJson{std::move(o)},std::move(message),false};
    }
};
[[nodiscard]] inline NativeJson native_timespan_json(ResourceTicks ticks){
    return NativeJson{static_cast<double>(ticks.count())/10000000.};
}
[[nodiscard]] inline std::optional<ResourceTicks> native_timespan_from_json(const NativeJson& n){
    long double seconds;
    if(auto p=std::get_if<double>(&n.value))seconds=*p;
    else if(auto p=std::get_if<std::int64_t>(&n.value))seconds=*p;
    else if(auto p=std::get_if<std::uint64_t>(&n.value))seconds=*p;
    else return {};
    auto ticks=seconds*10000000.L;
    if(!std::isfinite(ticks)||ticks>=static_cast<long double>(INT64_MAX)||ticks<static_cast<long double>(INT64_MIN))return {};
    return ResourceTicks(static_cast<std::int64_t>(ticks));
}
struct NativeCurrentSongInfo {NativePlaylistItemGetData item;ResourceTicks position{},length{};bool paused=false;};
struct NativeQueueInfo {NativePlaylistInfo playlist;std::int32_t playback_index=0;};
inline std::optional<NativeJson> native_playlist_item_json(const NativePlaylistItemGetData& item){
    NativeJson::Object o;
    auto add=[&](const char* k,const std::optional<ResourceText>& v){
        if(!v){o.emplace(k,NativeJson{});return true;}auto s=native_utf16_to_utf8(*v);if(!s)return false;
        o.emplace(k,NativeJson{std::move(*s)});return true;
    };
    if(!add("Link",item.link)||!add("Title",item.title)||!add("AudioType",item.audio_type))return {};
    return NativeJson{std::move(o)};
}
inline std::optional<NativeJson> native_playlist_json(const NativePlaylistInfo& info){
    auto id=native_utf16_to_utf8(info.id),title=native_utf16_to_utf8(info.title);if(!id||!title)return {};
    NativeJson::Object o{{"Id",NativeJson{std::move(*id)}},{"Title",NativeJson{std::move(*title)}},
        {"SongCount",NativeJson{static_cast<std::uint64_t>(info.song_count)}},{"DisplayOffset",NativeJson{static_cast<std::uint64_t>(info.display_offset)}}};
    if(info.items){NativeJson::Array a;for(auto& i:*info.items){auto n=native_playlist_item_json(i);if(!n)return {};a.push_back(std::move(*n));}
        o.emplace("Items",NativeJson{std::move(a)});}
    return NativeJson{std::move(o)};
}
inline std::optional<NativeJson> native_current_song_json(const NativeCurrentSongInfo& info){
    auto item=native_playlist_item_json(info.item);if(!item)return {};
    auto& o=std::get<NativeJson::Object>(item->value);
    o.emplace("Position",native_timespan_json(info.position));o.emplace("Length",native_timespan_json(info.length));o.emplace("Paused",NativeJson{info.paused});return item;
}
inline std::optional<NativeJson> native_queue_json(const NativeQueueInfo& info){
    auto item=native_playlist_json(info.playlist);if(!item)return {};
    std::get<NativeJson::Object>(item->value).emplace("PlaybackIndex",NativeJson{static_cast<std::int64_t>(info.playback_index)});return item;
}
} // namespace mssv
