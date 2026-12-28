// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of active YoutubeResolver and the provider data conversion paths.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_resource_resolver.h"
#include "mssv/native_ytdl.h"
#include <charconv>
#include <limits>

namespace mssv {
namespace provider_detail {
inline bool slug(std::u16string_view s,std::size_t max=128)noexcept{
    return !s.empty()&&s.size()<=max&&std::all_of(s.begin(),s.end(),[](auto c){
        return (c>=u'a'&&c<=u'z')||(c>=u'A'&&c<=u'Z')||(c>=u'0'&&c<=u'9')||c==u'_'||c==u'-';});
}
inline bool digits(std::u16string_view s)noexcept{
    return !s.empty()&&s.size()<=32&&std::all_of(s.begin(),s.end(),[](auto c){return c>=u'0'&&c<=u'9';});
}
struct Url {std::u16string_view host,path,query;};
inline std::optional<Url> split_url(std::u16string_view input)noexcept{
    if(input.starts_with(u"https://"))input.remove_prefix(8);
    else if(input.starts_with(u"http://"))input.remove_prefix(7);
    else if(input.find(u"://")!=input.npos)return {};
    if(input.empty()||input.find_first_of(u"\\\r\n\t ")!=input.npos||input.find(u'\0')!=input.npos)return {};
    auto slash=input.find_first_of(u"/?#");
    auto host=input.substr(0,slash);
    if(host.empty()||host.find_first_of(u"@:%")!=host.npos)return {};
    auto rest=slash==input.npos?std::u16string_view{}:input.substr(slash);
    auto hash=rest.find(u'#');rest=rest.substr(0,hash);
    auto q=rest.find(u'?');
    return Url{host,rest.substr(0,q),q==rest.npos?std::u16string_view{}:rest.substr(q+1)};
}
inline std::optional<std::u16string_view> query_value(std::u16string_view query,std::u16string_view key)noexcept{
    while(!query.empty()){
        auto amp=query.find(u'&');auto part=query.substr(0,amp);auto eq=part.find(u'=');
        if(eq!=part.npos&&part.substr(0,eq)==key)return part.substr(eq+1);
        if(amp==query.npos)break;
        query.remove_prefix(amp+1);
    }
    return {};
}
inline bool youtube_host(std::u16string_view h)noexcept{
    return h==u"youtube.com"||h==u"www.youtube.com"||h==u"m.youtube.com"||h==u"youtu.be"||h==u"www.youtu.be";
}
inline bool video_id(std::u16string_view id)noexcept{return id.size()==11&&slug(id,11);}
inline std::optional<ResourceText> yt_id(std::u16string_view uri){
    auto u=split_url(uri);if(!u||!youtube_host(u->host))return {};
    std::u16string_view id;
    if(u->host==u"youtu.be"||u->host==u"www.youtu.be"){
        if(!u->path.starts_with(u"/"))return {};
        id=u->path.substr(1);
    }else if(u->path.starts_with(u"/shorts/"))id=u->path.substr(8);
    else if(auto v=query_value(u->query,u"v"))id=*v;
    if(!video_id(id))return {};
    return ResourceText(id);
}
inline std::optional<ResourceTicks> yt_start(std::u16string_view uri)noexcept{
    auto u=split_url(uri);if(!u)return {};
    auto t=query_value(u->query,u"t");if(!t||!digits(*t))return {};
    std::int64_t sec=0;
    for(auto c:*t){sec=sec*10+c-u'0';if(sec>std::numeric_limits<std::int32_t>::max())return {};}
    return ResourceTicks(sec*10000000);
}
inline std::optional<ResourceText> yt_list(std::u16string_view uri){
    auto u=split_url(uri);if(!u||!youtube_host(u->host))return {};
    auto list=query_value(u->query,u"list");
    if(!list||!slug(*list,256))return {};
    return ResourceText(*list);
}
}
struct NativeYoutubeBackend {
    std::function<NativeResolveResult<NativeYtdlDump>(const NativeResolveContext&,std::u16string_view)> metadata;
    // Download returns an already admitted owned scratch path. Backend
    // remains responsible for partial files on failed/cancelled operations.
    std::function<NativeResolveResult<ResourceText>(const NativeResolveContext&,std::u16string_view)> download;
    std::function<void(std::u16string_view)> discard_download;
    std::function<NativeResolveResult<NativeYtdlPlaylistDump>(const NativeResolveContext&,std::u16string_view)> playlist,search;
    std::function<NativeResolveError(const NativeResolveContext&,std::u16string_view,const NativeResolver::ThumbnailConsumer&)> thumbnail;
};
class NativeYoutubeProvider {
    NativeYoutubeBackend backend_;
    NativeYoutubePlaybackMode mode_;
    using Play=NativeResolveResult<NativePlayResource>;
    [[nodiscard]] Play downloaded(const NativeResolveContext& c,NativeAudioResource resource,
        const NativeYtdlDump* known=nullptr)const{
        if(!backend_.download||!backend_.discard_download)return Play::failure(NativeResolveError::unavailable);
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        auto file=backend_.download(c,resource.resource_id);
        if(!file.ok())return Play::failure(file.error);
        struct Guard {
            const NativeYoutubeBackend& backend;const ResourceText& path;bool released=false;
            ~Guard(){if(!released)try{backend.discard_download(path);}catch(...){}}
        } guard{backend_,*file.value};
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        if(!c.admit||!c.admit(*file.value))return Play::failure(NativeResolveError::rejected);
        std::optional<NativeSongInfo> song;
        if(known){
            resource.title=known->auto_title().value_or(u"Youtube-"+resource.resource_id);
            song=native_ytdl_song_info(*known);
        }else if(backend_.metadata){
            auto meta=backend_.metadata(c,resource.resource_id);
            if(meta.ok()){
                resource.title=meta.value->auto_title().value_or(u"Youtube-"+resource.resource_id);
                song=native_ytdl_song_info(*meta.value);
            }
        }
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        if(!resource.title)resource.title=u"Youtube-"+resource.resource_id;
        NativePlayResource play{std::move(resource),*file.value,{},std::move(song),true,*file.value};
        auto result=Play::success(std::move(play));guard.released=true;return result;
    }
public:
    explicit NativeYoutubeProvider(NativeYoutubeBackend backend,NativeYoutubePlaybackMode mode=NativeYoutubePlaybackMode::hls_streaming)
        :backend_(std::move(backend)),mode_(mode){}
    [[nodiscard]] Play by_id(const NativeResolveContext& c,NativeAudioResource r)const{
        if(!provider_detail::video_id(r.resource_id))return Play::failure(NativeResolveError::invalid);
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        r.audio_type=u"youtube";
        if(mode_==NativeYoutubePlaybackMode::direct_download||mode_==NativeYoutubePlaybackMode::automatic){
            auto result=downloaded(c,r);
            if(result.ok()||mode_==NativeYoutubePlaybackMode::direct_download||
                result.error==NativeResolveError::cancelled||result.error==NativeResolveError::rejected||
                result.error==NativeResolveError::internal_error||result.error==NativeResolveError::cleanup_failed||
                result.error==NativeResolveError::authentication_required||result.error==NativeResolveError::provider_timeout)return result;
        }
        if(!backend_.metadata)return Play::failure(NativeResolveError::unavailable);
        auto data=backend_.metadata(c,r.resource_id);
        if(data.error==NativeResolveError::cleanup_failed)return Play::failure(data.error);
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        if(!data.ok()){
            if(data.error==NativeResolveError::rejected||data.error==NativeResolveError::cancelled||
                data.error==NativeResolveError::internal_error||data.error==NativeResolveError::authentication_required||
                data.error==NativeResolveError::provider_timeout||!backend_.download||!backend_.discard_download)
                return Play::failure(data.error);
            return downloaded(c,std::move(r));
        }
        const auto* available=data.value->formats?native_filter_best_enhanced(*data.value->formats):nullptr;
        if(!available){
            if(!backend_.download||!backend_.discard_download)return Play::failure(NativeResolveError::not_found);
            return downloaded(c,std::move(r),&*data.value);
        }
        if(!c.admit)return Play::failure(NativeResolveError::rejected);
        const auto* fmt=native_filter_best_enhanced(*data.value->formats,[&](const auto& candidate){
            return !c.cancelled()&&c.admit(*candidate.url);
        });
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        if(!fmt)return Play::failure(NativeResolveError::rejected);
        r.title=data.value->auto_title().value_or(u"Youtube-"+r.resource_id);
        return Play::success({std::move(r),*fmt->url,{},native_ytdl_song_info(*data.value),false,{}});
    }
    [[nodiscard]] NativeResolver resolver()const{
        // Value captures keep provider callbacks alive independent of factory.
        auto self=*this;
        NativeResolver out;out.resolver_for=u"youtube";
        out.match_resource=[](const auto&,auto uri){
            auto u=provider_detail::split_url(uri);
            return u&&provider_detail::youtube_host(u->host)?NativeMatchCertainty::always:NativeMatchCertainty::never;
        };
        out.match_playlist=[](const auto&,auto uri){return provider_detail::yt_list(uri)?NativeMatchCertainty::always:NativeMatchCertainty::never;};
        out.by_id=[self](const auto& c,const auto& r){return self.by_id(c,r);};
        out.resource=[self](const auto& c,auto uri){
            auto id=provider_detail::yt_id(uri);if(!id)return Play::failure(NativeResolveError::invalid);
            auto result=self.by_id(c,{*id,{},u"youtube",{}});
            if(result.ok())if(auto start=provider_detail::yt_start(uri)){
                if(!result.value->play_info)result.value->play_info.emplace();
                result.value->play_info->start_offset=start;
            }
            return result;
        };
        out.restore_link=[](const auto&,const auto& r){
            using R=NativeResolveResult<ResourceText>;
            return provider_detail::video_id(r.resource_id)?R::success(u"https://youtu.be/"+r.resource_id):R::failure(NativeResolveError::invalid);
        };
        out.playlist=[self](const auto& c,auto uri){
            using R=NativeResolveResult<NativePlaylist>;
            auto id=provider_detail::yt_list(uri);if(!id)return R::failure(NativeResolveError::invalid);
            if(!self.backend_.playlist)return R::failure(NativeResolveError::unavailable);
            auto data=self.backend_.playlist(c,uri);
            if(!data.ok())return R::failure(data.error);
            if(!data.value->entries)return R::failure(NativeResolveError::provider_error);
            NativePlaylist list;list.set_title(data.value->title.value_or(u"youtube-"+*id));
            for(const auto& item:*data.value->entries)
                if(item.id&&provider_detail::video_id(*item.id)&&
                    list.add({{*item.id,item.title,u"youtube",{}},{}})==PlaylistEdit::full)break;
            return R::success(std::move(list));
        };
        out.search=[self](const auto& c,auto query){
            using R=NativeResolveResult<std::vector<NativeAudioResource>>;
            if(!self.backend_.search)return R::failure(NativeResolveError::unavailable);
            auto data=self.backend_.search(c,query);
            if(!data.ok())return R::failure(data.error);
            if(!data.value->entries)return R::failure(NativeResolveError::provider_error);
            std::vector<NativeAudioResource> results;
            for(const auto& item:*data.value->entries){
                if(results.size()>=10)break;
                if(item.id&&provider_detail::video_id(*item.id))results.push_back({*item.id,item.title,u"youtube",{}});
            }
            return R::success(std::move(results));
        };
        out.thumbnail=[self](const auto& c,const auto& r,const auto& consumer){
            if(!self.backend_.thumbnail)return NativeResolveError::unavailable;
            if(!provider_detail::video_id(r.resource.resource_id))return NativeResolveError::invalid;
            auto url=u"https://i.ytimg.com/vi/"+r.resource.resource_id+u"/mqdefault.jpg";
            if(!c.admit||!c.admit(url))return NativeResolveError::rejected;
            return self.backend_.thumbnail(c,url,consumer);
        };
        return out;
    }
};
} // namespace mssv
