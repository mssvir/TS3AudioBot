// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of MediaResolver.cs, including local/remote resource and playlist flow.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_resource_resolver.h"
#include "mssv/native_audio_tags.h"
#include <cstddef>
#include <memory>

namespace mssv {
enum class NativeMediaKind { missing,file,directory,web };
enum class NativeMediaPlaylistKind { m3u,pls,wpl,zpl,unsupported };
struct NativeMediaProbe {
    ResourceText full_uri;
    std::optional<ResourceText> title;
    bool icy_stream=false;
    std::shared_ptr<const std::vector<std::byte>> image;
};
// Apply bytes read from an admitted media descriptor. Preserve existing
// probe fields on malformed/unsupported tags; ICY metadata remains separate.
inline bool native_apply_media_tag(NativeMediaProbe& probe,std::span<const std::byte> bytes){
    if(probe.icy_stream)return false;
    auto tag=native_read_audio_tag(bytes);if(!tag)return false;
    auto image=tag->picture?std::make_shared<const std::vector<std::byte>>(std::move(*tag->picture)):nullptr;
    if(tag->title)probe.title=std::move(tag->title);
    if(image)probe.image=std::move(image);
    return true;
}
struct NativeMediaPlaylistData {
    std::optional<ResourceText> title;
    struct Entry { ResourceText path;std::optional<ResourceText> title; };
    std::vector<Entry> entries;
};
// The backend must resolve relative paths under admitted bot/global music
// roots, reject traversal/symlinks outside them, and own file descriptors
// through probing. For remote URLs, it must enforce actual endpoint policy.
struct NativeMediaBackend {
    std::function<NativeMediaKind(const NativeResolveContext&,std::u16string_view)> classify;
    std::function<NativeResolveResult<NativeMediaProbe>(const NativeResolveContext&,std::u16string_view)> probe;
    std::function<NativeResolveResult<std::vector<ResourceText>>(const NativeResolveContext&,std::u16string_view)> enumerate;
    std::function<NativeResolveResult<NativeMediaPlaylistData>(const NativeResolveContext&,std::u16string_view)> read_playlist;
};
[[nodiscard]] inline NativeMediaPlaylistKind native_media_playlist_kind(std::u16string_view uri,
    std::optional<std::u16string_view> mime={}){
    auto lower=[](std::u16string_view v){
        ResourceText s(v);
        for(auto& c:s)if(c>=u'A'&&c<=u'Z')c=static_cast<char16_t>(c+32);
        return s;
    };
    if(mime){
        auto m=lower(mime->substr(0,mime->find(u';')));
        while(!m.empty()&&m.back()==u' ')m.pop_back();
        if(m==u"application/mpegurl"||m==u"application/x-mpegurl"||m==u"audio/mpegurl"||
            m==u"audio/x-mpegurl"||m==u"application/vnd.apple.mpegurl"||m==u"application/vnd.apple.mpegurl.audio")
            return NativeMediaPlaylistKind::m3u;
        if(m==u"audio/x-scpls"||m==u"application/x-scpls"||m==u"application/pls+xml")return NativeMediaPlaylistKind::pls;
        if(m!=u"application/octet-stream"&&m!=u"text/plain"&&!m.empty())return NativeMediaPlaylistKind::unsupported;
    }
    auto path=lower(uri.substr(0,uri.find_first_of(u"?#")));
    if(path.ends_with(u".m3u")||path.ends_with(u".m3u8"))return NativeMediaPlaylistKind::m3u;
    if(path.ends_with(u".pls"))return NativeMediaPlaylistKind::pls;
    if(path.ends_with(u".wpl"))return NativeMediaPlaylistKind::wpl;
    if(path.ends_with(u".zpl"))return NativeMediaPlaylistKind::zpl;
    return NativeMediaPlaylistKind::unsupported;
}
class NativeMediaProvider {
    NativeMediaBackend backend_;
    using Play=NativeResolveResult<NativePlayResource>;
    static bool admitted(const NativeResolveContext& c,std::u16string_view value){
        return !value.empty()&&c.admit&&c.admit(value);
    }
    static bool blank(const std::optional<ResourceText>& value){
        return !value||std::all_of(value->begin(),value->end(),[](char16_t ch){return ch<=u' ';});
    }
    static ResourceText filename(std::u16string_view value){
        value=value.substr(0,value.find_first_of(u"?#"));
        while(value.ends_with(u"/")||value.ends_with(u"\\"))value.remove_suffix(1);
        auto p=value.find_last_of(u"/\\");
        return ResourceText(p==value.npos?value:value.substr(p+1));
    }
    [[nodiscard]] Play by_id(const NativeResolveContext& c,NativeAudioResource r)const{
        if(!backend_.probe)return Play::failure(NativeResolveError::unavailable);
        if(c.cancelled())return Play::failure(NativeResolveError::cancelled);
        if(!admitted(c,r.resource_id))return Play::failure(NativeResolveError::rejected);
        auto data=backend_.probe(c,r.resource_id);
        if(!data.ok())return Play::failure(data.error);
        if(!admitted(c,data.value->full_uri))return Play::failure(NativeResolveError::rejected);
        if(data.value->icy_stream)r.title=data.value->title;
        else if(!r.title)r.title=blank(data.value->title)?r.resource_id:*data.value->title;
        NativePlayResource out{std::move(r),data.value->full_uri,{},{},false,{}};
        out.icy_stream=data.value->icy_stream;
        if(!out.icy_stream)out.embedded_image=data.value->image;
        return Play::success(std::move(out));
    }
    [[nodiscard]] NativeResolveResult<NativePlaylist> playlist(const NativeResolveContext& c,std::u16string_view uri)const{
        using R=NativeResolveResult<NativePlaylist>;
        if(!admitted(c,uri))return R::failure(NativeResolveError::rejected);
        if(c.cancelled())return R::failure(NativeResolveError::cancelled);
        auto kind=backend_.classify?backend_.classify(c,uri):NativeMediaKind::missing;
        NativePlaylist list;list.set_title(filename(uri));
        if(kind==NativeMediaKind::directory){
            if(!backend_.enumerate||!backend_.probe)return R::failure(NativeResolveError::unavailable);
            auto entries=backend_.enumerate(c,uri);
            if(!entries.ok())return R::failure(entries.error);
            for(const auto& item:*entries.value){
                if(c.cancelled())return R::failure(NativeResolveError::cancelled);
                if(!admitted(c,item))continue;
                auto data=backend_.probe(c,item);
                if(!data.ok()||!admitted(c,data.value->full_uri))continue;
                auto title=blank(data.value->title)?data.value->full_uri:*data.value->title;
                if(list.add({{data.value->full_uri,std::move(title),u"media",{}},{}})==PlaylistEdit::full)break;
            }
        }else{
            if(!backend_.read_playlist)return R::failure(NativeResolveError::unavailable);
            auto data=backend_.read_playlist(c,uri);
            if(!data.ok())return R::failure(data.error);
            if(!blank(data.value->title))list.set_title(*data.value->title);
            for(auto& entry:data.value->entries){
                if(c.cancelled())return R::failure(NativeResolveError::cancelled);
                // Preserve raw relative resource IDs for later admitted
                // resolution; no entry is opened or fetched here.
                if(entry.path.empty()||entry.path.find(u'\0')!=entry.path.npos)continue;
                if(list.add({{std::move(entry.path),std::move(entry.title),u"media",{}},{}})==PlaylistEdit::full)break;
            }
        }
        return R::success(std::move(list));
    }
public:
    explicit NativeMediaProvider(NativeMediaBackend backend):backend_(std::move(backend)){}
    [[nodiscard]] NativeResolver resolver()const{
        auto self=*this;NativeResolver r;r.resolver_for=u"media";
        r.match_resource=[self](const auto& c,auto uri){
            auto kind=self.backend_.classify?self.backend_.classify(c,uri):NativeMediaKind::missing;
            return kind==NativeMediaKind::file?NativeMatchCertainty::always:NativeMatchCertainty::only_if_last;
        };
        r.match_playlist=[self](const auto& c,auto uri){
            auto kind=self.backend_.classify?self.backend_.classify(c,uri):NativeMediaKind::missing;
            return kind==NativeMediaKind::file||kind==NativeMediaKind::directory?NativeMatchCertainty::always:NativeMatchCertainty::only_if_last;
        };
        r.resource=[self](const auto& c,auto uri){return self.by_id(c,{ResourceText(uri),{},u"media",{}});};
        r.by_id=[self](const auto& c,const auto& res){return self.by_id(c,res);};
        r.restore_link=[](const auto&,const auto& res){return NativeResolveResult<ResourceText>::success(res.resource_id);};
        r.playlist=[self](const auto& c,auto uri){return self.playlist(c,uri);};
        r.thumbnail=[self](const auto& c,const auto& res,const auto& consumer){
            if(c.cancelled())return NativeResolveError::cancelled;
            auto image=res.embedded_image;
            if(!image){
                if(!self.backend_.probe)return NativeResolveError::unavailable;
                if(!admitted(c,res.play_uri))return NativeResolveError::rejected;
                auto data=self.backend_.probe(c,res.play_uri);
                if(!data.ok())return data.error;
                image=data.value->image;
            }
            if(!image||image->empty())return NativeResolveError::not_found;
            if(image->size()>8*1024*1024)return NativeResolveError::rejected;
            if(c.cancelled())return NativeResolveError::cancelled;
            return consumer(*image)?NativeResolveError::none:NativeResolveError::provider_error;
        };
        return r;
    }
};
} // namespace mssv
