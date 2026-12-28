// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of BandcampResolver, SoundcloudResolver and TwitchResolver domain logic.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_youtube_provider.h"
#include <map>

namespace mssv {
namespace provider_detail {
using Play=NativeResolveResult<NativePlayResource>;
using Text=NativeResolveResult<ResourceText>;
inline bool admitted(const NativeResolveContext& c,std::u16string_view url){
    return !url.empty()&&c.admit&&c.admit(url);
}
struct BandcampTrack { ResourceText artist,track; };
inline std::optional<BandcampTrack> bandcamp_track(std::u16string_view uri){
    auto u=split_url(uri);
    constexpr std::u16string_view suffix=u".bandcamp.com";
    if(!u||!u->host.ends_with(suffix)||!u->path.starts_with(u"/track/"))return {};
    auto artist=u->host.substr(0,u->host.size()-suffix.size()),track=u->path.substr(7);
    if(track.ends_with(u"/"))track.remove_suffix(1);
    if(!slug(artist)||!slug(track))return {};
    return BandcampTrack{ResourceText(artist),ResourceText(track)};
}
inline ResourceText bandcamp_embed(std::u16string_view id){return u"https://bandcamp.com/EmbeddedPlayer/v=2/track="+ResourceText(id);}
inline ResourceText bandcamp_link(std::u16string_view artist,std::u16string_view track){
    return u"https://"+ResourceText(artist)+u".bandcamp.com/track/"+ResourceText(track);
}
inline bool soundcloud_link(std::u16string_view uri){
    auto u=split_url(uri);
    return u&&(u->host==u"soundcloud.com"||u->host==u"www.soundcloud.com"||u->host==u"on.soundcloud.com");
}
inline std::optional<ResourceText> twitch_channel(std::u16string_view uri){
    auto u=split_url(uri);
    if(!u||(u->host!=u"twitch.tv"&&u->host!=u"www.twitch.tv")||!u->path.starts_with(u"/"))return {};
    auto channel=u->path.substr(1);channel=channel.substr(0,channel.find(u'/'));
    if(!slug(channel,64))return {};
    return ResourceText(channel);
}
}
// Typed provider data; actual HTTP/HTML/JSON extraction and credentials are
// supplied by a trusted bounded backend. No embedded client credentials.
struct NativeBandcampTrackData {
    ResourceText id,title,mp3_url;
    std::optional<ResourceText> art_id;
};
struct NativeBandcampBackend {
    std::function<NativeResolveResult<NativeBandcampTrackData>(const NativeResolveContext&,std::u16string_view)> track_page;
    std::function<NativeResolveResult<NativeBandcampTrackData>(const NativeResolveContext&,std::u16string_view)> embedded;
    std::function<NativeResolveError(const NativeResolveContext&,std::u16string_view,const NativeResolver::ThumbnailConsumer&)> thumbnail;
};
class NativeBandcampProvider {
    NativeBandcampBackend backend_;
    using Play=provider_detail::Play;
    [[nodiscard]] static Play make_play(const NativeResolveContext& c,NativeAudioResource r,const NativeBandcampTrackData& d){
        if(!provider_detail::admitted(c,d.mp3_url))return Play::failure(NativeResolveError::rejected);
        if(!r.title||r.title->empty())r.title=d.title.empty()?u"Bandcamp (id: "+r.resource_id+u")":d.title;
        if(d.art_id&&provider_detail::digits(*d.art_id)){
            if(!r.additional)r.additional.emplace();
            r.additional->insert_or_assign(u"art_id",*d.art_id);
        }
        return Play::success({std::move(r),d.mp3_url,{},{},false,{}});
    }
public:
    explicit NativeBandcampProvider(NativeBandcampBackend b):backend_(std::move(b)){}
    [[nodiscard]] NativeResolver resolver()const{
        auto self=*this;NativeResolver r;r.resolver_for=u"bandcamp";
        r.match_resource=[](const auto&,auto uri){return provider_detail::bandcamp_track(uri)?NativeMatchCertainty::always:NativeMatchCertainty::never;};
        r.resource=[self](const auto& c,auto uri){
            auto match=provider_detail::bandcamp_track(uri);
            if(!match)return Play::failure(NativeResolveError::invalid);
            if(!self.backend_.track_page)return Play::failure(NativeResolveError::unavailable);
            auto url=provider_detail::bandcamp_link(match->artist,match->track);
            if(!provider_detail::admitted(c,url))return Play::failure(NativeResolveError::rejected);
            auto data=self.backend_.track_page(c,url);
            if(!data.ok())return Play::failure(data.error);
            if(!provider_detail::digits(data.value->id))return Play::failure(NativeResolveError::provider_error);
            NativeAudioResource res{data.value->id,data.value->title,u"bandcamp",{}};
            (void)res.add(u"artist",match->artist);(void)res.add(u"track",match->track);
            return make_play(c,std::move(res),*data.value);
        };
        r.by_id=[self](const auto& c,const auto& res){
            if(!provider_detail::digits(res.resource_id))return Play::failure(NativeResolveError::invalid);
            if(!self.backend_.embedded)return Play::failure(NativeResolveError::unavailable);
            auto url=provider_detail::bandcamp_embed(res.resource_id);
            if(!provider_detail::admitted(c,url))return Play::failure(NativeResolveError::rejected);
            auto data=self.backend_.embedded(c,url);
            if(!data.ok())return Play::failure(data.error);
            if(!data.value->id.empty()&&data.value->id!=res.resource_id)return Play::failure(NativeResolveError::provider_error);
            return make_play(c,res,*data.value);
        };
        r.restore_link=[](const auto&,const auto& res){
            using R=provider_detail::Text;
            auto artist=res.get(u"artist"),track=res.get(u"track");
            if(artist&&track&&provider_detail::slug(*artist)&&provider_detail::slug(*track))
                return R::success(provider_detail::bandcamp_link(*artist,*track));
            if(!provider_detail::digits(res.resource_id))return R::failure(NativeResolveError::invalid);
            return R::success(provider_detail::bandcamp_embed(res.resource_id));
        };
        r.thumbnail=[self](const auto& c,const auto& play,const auto& consumer){
            if(!self.backend_.thumbnail)return NativeResolveError::unavailable;
            std::optional<ResourceText> art;
            if(auto a=play.resource.get(u"art_id"))art=*a;
            if(!art){
                if(!self.backend_.embedded||!provider_detail::digits(play.resource.resource_id))return NativeResolveError::unavailable;
                auto url=provider_detail::bandcamp_embed(play.resource.resource_id);
                if(!provider_detail::admitted(c,url))return NativeResolveError::rejected;
                auto data=self.backend_.embedded(c,url);
                if(!data.ok())return data.error;
                art=data.value->art_id;
            }
            if(!art||!provider_detail::digits(*art))return NativeResolveError::not_found;
            auto url=u"https://f4.bcbits.com/img/a"+*art+u"_4.jpg";
            if(!provider_detail::admitted(c,url))return NativeResolveError::rejected;
            return self.backend_.thumbnail(c,url,consumer);
        };
        return r;
    }
};
struct NativeSoundcloudTrack {
    std::int64_t id=0;
    std::optional<ResourceText> title,artist_permalink,track_permalink,artwork_url;
};
struct NativeSoundcloudPlaylist {std::optional<ResourceText> title;std::vector<NativeSoundcloudTrack> tracks;};
struct NativeSoundcloudBackend {
    std::function<NativeResolveResult<NativeSoundcloudTrack>(const NativeResolveContext&,std::u16string_view)> resolve_track,track_by_id;
    std::function<NativeResolveResult<NativeSoundcloudPlaylist>(const NativeResolveContext&,std::u16string_view)> resolve_playlist;
    std::function<NativeResolveResult<ResourceText>(const NativeResolveContext&,std::u16string_view)> stream_by_id;
    std::function<NativeResolveResult<NativeYtdlDump>(const NativeResolveContext&,std::u16string_view)> fallback_metadata;
    std::function<NativeResolveError(const NativeResolveContext&,std::u16string_view,const NativeResolver::ThumbnailConsumer&)> thumbnail;
};
class NativeSoundcloudProvider {
    NativeSoundcloudBackend backend_;
    using Play=provider_detail::Play;
    static std::optional<NativeAudioResource> convert(const NativeSoundcloudTrack& t){
        if(t.id<=0||!t.title||!t.artist_permalink||!t.track_permalink||
            !provider_detail::slug(*t.artist_permalink)||!provider_detail::slug(*t.track_permalink))return {};
        auto ascii=std::to_string(t.id);
        NativeAudioResource r{ResourceText(ascii.begin(),ascii.end()),t.title,u"soundcloud",{}};
        (void)r.add(u"artist",*t.artist_permalink);(void)r.add(u"track",*t.track_permalink);return r;
    }
    static ResourceText restore(const NativeAudioResource& r){
        auto a=r.get(u"artist"),t=r.get(u"track");
        if(a&&t&&provider_detail::slug(*a)&&provider_detail::slug(*t))return u"https://soundcloud.com/"+*a+u"/"+*t;
        if(provider_detail::soundcloud_link(r.resource_id))return r.resource_id;
        return u"https://soundcloud.com";
    }
    [[nodiscard]] Play direct(const NativeResolveContext& c,NativeAudioResource r)const{
        if(!backend_.stream_by_id)return Play::failure(NativeResolveError::unavailable);
        if(!provider_detail::digits(r.resource_id))return Play::failure(NativeResolveError::invalid);
        auto url=backend_.stream_by_id(c,r.resource_id);
        if(!url.ok())return Play::failure(url.error);
        if(!provider_detail::admitted(c,*url.value))return Play::failure(NativeResolveError::rejected);
        return Play::success({std::move(r),std::move(*url.value),{},{},false,{}});
    }
    [[nodiscard]] Play from_url(const NativeResolveContext& c,std::u16string_view uri)const{
        if(!provider_detail::soundcloud_link(uri))return Play::failure(NativeResolveError::invalid);
        if(!provider_detail::admitted(c,uri))return Play::failure(NativeResolveError::rejected);
        if(backend_.resolve_track){
            auto track=backend_.resolve_track(c,uri);
            if(track.ok()){
                auto res=convert(*track.value);
                if(!res)return Play::failure(NativeResolveError::provider_error);
                return direct(c,std::move(*res));
            }
            if(track.error==NativeResolveError::cancelled||track.error==NativeResolveError::rejected)return Play::failure(track.error);
        }
        if(!backend_.fallback_metadata)return Play::failure(NativeResolveError::unavailable);
        auto data=backend_.fallback_metadata(c,uri);
        if(!data.ok())return Play::failure(data.error);
        auto* format=data.value->formats?native_filter_best(*data.value->formats):nullptr;
        if(!format)return Play::failure(NativeResolveError::not_found);
        if(!provider_detail::admitted(c,*format->url))return Play::failure(NativeResolveError::rejected);
        return Play::success({{ResourceText(uri),data.value->title.value_or(u"Soundcloud-"+ResourceText(uri)),u"soundcloud",{}},
            *format->url,{},native_ytdl_song_info(*data.value),false,{}});
    }
public:
    explicit NativeSoundcloudProvider(NativeSoundcloudBackend b):backend_(std::move(b)){}
    [[nodiscard]] NativeResolver resolver()const{
        auto self=*this;NativeResolver r;r.resolver_for=u"soundcloud";
        r.match_resource=[](const auto&,auto uri){return provider_detail::soundcloud_link(uri)?NativeMatchCertainty::always:NativeMatchCertainty::never;};
        r.match_playlist=r.match_resource;
        r.resource=[self](const auto& c,auto uri){return self.from_url(c,uri);};
        r.by_id=[self](const auto& c,const auto& res){
            if(provider_detail::soundcloud_link(res.resource_id))return self.from_url(c,res.resource_id);
            if(!provider_detail::digits(res.resource_id))return Play::failure(NativeResolveError::invalid);
            if(res.title)return self.direct(c,res);
            if(self.backend_.track_by_id){
                auto data=self.backend_.track_by_id(c,res.resource_id);
                if(data.ok()){
                    auto mapped=convert(*data.value);
                    if(!mapped||mapped->resource_id!=res.resource_id)return Play::failure(NativeResolveError::provider_error);
                    return self.direct(c,std::move(*mapped));
                }
                if(data.error==NativeResolveError::cancelled||data.error==NativeResolveError::rejected)return Play::failure(data.error);
            }
            auto link=restore(res);
            if(link==u"https://soundcloud.com")return Play::failure(NativeResolveError::not_found);
            return self.from_url(c,link);
        };
        r.restore_link=[](const auto&,const auto& res){return provider_detail::Text::success(restore(res));};
        r.playlist=[self](const auto& c,auto uri){
            using R=NativeResolveResult<NativePlaylist>;
            if(!provider_detail::soundcloud_link(uri))return R::failure(NativeResolveError::invalid);
            if(!self.backend_.resolve_playlist)return R::failure(NativeResolveError::unavailable);
            if(!provider_detail::admitted(c,uri))return R::failure(NativeResolveError::rejected);
            auto data=self.backend_.resolve_playlist(c,uri);
            if(!data.ok())return R::failure(data.error);
            if(!data.value->title)return R::failure(NativeResolveError::provider_error);
            NativePlaylist list;list.set_title(*data.value->title);
            for(const auto& item:data.value->tracks)
                if(auto mapped=convert(item);mapped&&list.add({std::move(*mapped),{}})==PlaylistEdit::full)break;
            return R::success(std::move(list));
        };
        r.thumbnail=[self](const auto& c,const auto& res,const auto& consumer){
            if(!self.backend_.track_by_id||!self.backend_.thumbnail)return NativeResolveError::unavailable;
            if(!provider_detail::digits(res.resource.resource_id))return NativeResolveError::invalid;
            auto data=self.backend_.track_by_id(c,res.resource.resource_id);
            if(!data.ok())return data.error;
            if(!data.value->artwork_url)return NativeResolveError::not_found;
            auto url=*data.value->artwork_url;
            for(std::size_t p=0;(p=url.find(u"-large",p))!=url.npos;){url.replace(p,6,u"-t300x300");p+=9;}
            if(!provider_detail::admitted(c,url))return NativeResolveError::rejected;
            return self.backend_.thumbnail(c,url,consumer);
        };
        return r;
    }
};
enum class NativeTwitchQuality {unknown,chunked,high,medium,low,mobile,audio_only};
struct NativeTwitchStream {
    NativeTwitchQuality quality=NativeTwitchQuality::unknown;
    std::int32_t bandwidth=0;
    std::optional<ResourceText> codec,url;
};
struct NativeTwitchBackend {
    // Performs authorized provider token/manifest retrieval and parsing.
    std::function<NativeResolveResult<std::vector<NativeTwitchStream>>(const NativeResolveContext&,std::u16string_view)> streams;
};
class NativeTwitchProvider {
    NativeTwitchBackend backend_;
    using Play=provider_detail::Play;
    [[nodiscard]] Play by_id(const NativeResolveContext& c,NativeAudioResource r)const{
        if(!provider_detail::slug(r.resource_id,64))return Play::failure(NativeResolveError::invalid);
        if(!backend_.streams)return Play::failure(NativeResolveError::unavailable);
        auto data=backend_.streams(c,r.resource_id);
        if(!data.ok())return Play::failure(data.error);
        for(const auto& stream:*data.value){
            if(stream.quality!=NativeTwitchQuality::audio_only)continue;
            if(!stream.url)return Play::failure(NativeResolveError::not_found);
            if(!provider_detail::admitted(c,*stream.url))return Play::failure(NativeResolveError::rejected);
            if(!r.title)r.title=u"Twitch channel: "+r.resource_id;
            return Play::success({std::move(r),*stream.url,{},{},false,{}});
        }
        return Play::failure(NativeResolveError::not_found);
    }
public:
    explicit NativeTwitchProvider(NativeTwitchBackend b):backend_(std::move(b)){}
    [[nodiscard]] NativeResolver resolver()const{
        auto self=*this;NativeResolver r;r.resolver_for=u"twitch";
        r.match_resource=[](const auto&,auto uri){return provider_detail::twitch_channel(uri)?NativeMatchCertainty::always:NativeMatchCertainty::never;};
        r.resource=[self](const auto& c,auto uri){
            auto channel=provider_detail::twitch_channel(uri);
            if(!channel)return Play::failure(NativeResolveError::invalid);
            return self.by_id(c,{*channel,{},u"twitch",{}});
        };
        r.by_id=[self](const auto& c,const auto& res){return self.by_id(c,res);};
        r.restore_link=[](const auto&,const auto& res){
            using R=provider_detail::Text;
            return provider_detail::slug(res.resource_id,64)?R::success(u"https://www.twitch.tv/"+res.resource_id):R::failure(NativeResolveError::invalid);
        };
        return r;
    }
};
} // namespace mssv
