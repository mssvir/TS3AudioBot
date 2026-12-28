// TS3AudioBot contributors. Licensed under OSL-3.0.
// YouTube Data API and legacy player response DTOs, independent of yt-dlp models.
#pragma once
#include "mssv/native_json.h"
#include <cstdint>
#include <limits>
#include <type_traits>
#include <optional>
#include <string>
#include <vector>
namespace mssv::youtube_json {
namespace detail {
template<class T> bool field(const NativeJson& parent,std::string_view key,std::optional<T>& result);
template<class T> bool decode(const NativeJson& n,T& out){
    if constexpr(std::is_same_v<T,std::string>||std::is_same_v<T,bool>){
        auto p=std::get_if<T>(&n.value);if(!p)return false;out=*p;return true;
    }else if constexpr(std::is_same_v<T,std::int32_t>){
        if(auto p=std::get_if<std::int64_t>(&n.value)){
            if(*p<INT32_MIN||*p>INT32_MAX)return false;out=static_cast<T>(*p);return true;
        }
        if(auto p=std::get_if<std::uint64_t>(&n.value)){
            if(*p>INT32_MAX)return false;out=static_cast<T>(*p);return true;
        }return false;
    }else return out.read(n);
}
template<class T> bool decode(const NativeJson& n,std::vector<T>& out){
    auto p=std::get_if<NativeJson::Array>(&n.value);if(!p||p->size()>4096)return false;
    out.reserve(p->size());
    for(const auto& node:*p){T value{};if(!decode(node,value))return false;out.push_back(std::move(value));}
    return true;
}
template<class T> bool field(const NativeJson& parent,std::string_view key,std::optional<T>& result){
    auto p=parent.member(key);if(!p||std::holds_alternative<std::nullptr_t>(p->value)){result.reset();return true;}
    T value{};if(!decode(*p,value))return false;result=std::move(value);return true;
}
template<class T> bool field(const NativeJson& parent,std::string_view key,T& result){
    auto p=parent.member(key);if(!p){result=T{};return true;}return decode(*p,result);
}
inline bool object(const NativeJson& n){return std::holds_alternative<NativeJson::Object>(n.value);}
}
struct Thumbnail{
    std::optional<std::string> url;std::int32_t height=0,width=0;
    bool read(const NativeJson& n){using detail::field;
        // Accept correct API spelling as well as the old DTO's "heigth".
        return detail::object(n)&&field(n,"url",url)&&field(n,n.member("height")?"height":"heigth",height)&&field(n,"width",width);}
};
struct ThumbnailList{
    std::optional<Thumbnail> default_,medium,high,standard,maxres;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"default",default_)&&field(n,"medium",medium)&&field(n,"high",high)&&field(n,"standard",standard)&&field(n,"maxres",maxres);}
};
struct ContentDetails{
    std::optional<std::string> video_id;
    bool read(const NativeJson& n){return detail::object(n)&&detail::field(n,"videoId",video_id);}
};
struct Snippet{
    std::optional<std::string> title;std::optional<ThumbnailList> thumbnails;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"title",title)&&field(n,"thumbnails",thumbnails);}
};
struct Video{
    std::optional<ContentDetails> content_details;std::optional<Snippet> snippet;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"contentDetails",content_details)&&field(n,"snippet",snippet);}
};
struct VideoListResponse{
    std::optional<std::string> next_page_token;std::optional<std::vector<Video>> items;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"nextPageToken",next_page_token)&&field(n,"items",items);}
};
struct SearchResult{
    std::optional<ContentDetails> id;std::optional<Snippet> snippet;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"id",id)&&field(n,"snippet",snippet);}
};
struct SearchListResponse{
    std::optional<std::vector<SearchResult>> items;
    bool read(const NativeJson& n){return detail::object(n)&&detail::field(n,"items",items);}
};
struct StreamingData{
    std::optional<std::string> dash_manifest_url,hls_manifest_url;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"dashManifestUrl",dash_manifest_url)&&field(n,"hlsManifestUrl",hls_manifest_url);}
};
struct VideoDetails{
    std::optional<std::string> title;std::optional<bool> is_live;bool use_cipher=false,is_live_content=false;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"title",title)&&field(n,"isLive",is_live)&&field(n,"useCipher",use_cipher)&&field(n,"isLiveContent",is_live_content);}
};
struct PlayerResponse{
    std::optional<StreamingData> streaming_data;std::optional<VideoDetails> video_details;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"streamingData",streaming_data)&&field(n,"videoDetails",video_details);}
};
struct PlayFormat{
    std::optional<std::string> mime_type,cipher,url;std::int32_t bitrate=0;
    bool read(const NativeJson& n){using detail::field;return detail::object(n)&&field(n,"mimeType",mime_type)&&field(n,"bitrate",bitrate)&&field(n,"cipher",cipher)&&field(n,"url",url);}
};
template<class T> [[nodiscard]] std::optional<T> parse(std::string_view json){
    auto root=NativeJsonParser::parse(json);if(!root)return {};
    T value{};if(!detail::decode(*root,value))return {};return value;
}
} // namespace mssv::youtube_json
