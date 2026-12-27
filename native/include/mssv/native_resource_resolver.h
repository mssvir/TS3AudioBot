// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of ResourceFactories/ResourceResolver.cs, ResolveContext.cs and
// resolver interfaces. Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_resource_playlist.h"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <type_traits>
#include <string_view>
#include <utility>
#include <vector>

namespace mssv {
enum class NativeMatchCertainty { never, only_if_last, always };
enum class NativeResolveError { none, invalid, unavailable, rejected, not_found, provider_error, internal_error, cancelled, cleanup_failed,
    authentication_required,no_playable_format,network_error,provider_timeout };
template<class T>
struct NativeResolveResult {
    std::optional<T> value;
    NativeResolveError error=NativeResolveError::unavailable;
    [[nodiscard]] bool ok()const noexcept{return error==NativeResolveError::none&&value.has_value();}
    [[nodiscard]] static NativeResolveResult success(T result){return {std::move(result),NativeResolveError::none};}
    [[nodiscard]] static NativeResolveResult failure(NativeResolveError e){return {{},e};}
};
struct NativeResolveContext {
    std::stop_token stop;
    std::chrono::steady_clock::time_point deadline;
    // Admission must be provided by the owning service. Each resolver must
    // also enforce it on redirects, resolved endpoints, file paths and
    // subprocess arguments; a string-level admission is not SSRF protection.
    std::function<bool(std::u16string_view)> admit;
    // Worker custody mode: even a cancelled/failed result must return a
    // temporary resource to its retirement owner. ok() remains false.
    bool retain_failed_temporary=false;
    [[nodiscard]] bool cancelled()const noexcept{
        return stop.stop_requested()||std::chrono::steady_clock::now()>=deadline;
    }
};
[[nodiscard]] inline std::u16string_view extract_native_bb_url(std::u16string_view input)noexcept{
    auto start=input.find(u"[URL]");
    if(start==input.npos)return input;
    start+=5;
    auto end=input.find(u"[/URL]",start);
    if(end==input.npos||end==start)return input;
    auto inner=input.substr(start,end-start);
    if(inner.find(u'\n')!=inner.npos)return input;
    return inner;
}
struct NativeResolver {
    using Match=std::function<NativeMatchCertainty(const NativeResolveContext&,std::u16string_view)>;
    ResourceText resolver_for;
    Match match_resource,match_playlist;
    std::function<NativeResolveResult<NativePlayResource>(const NativeResolveContext&,std::u16string_view)> resource;
    std::function<NativeResolveResult<NativePlayResource>(const NativeResolveContext&,const NativeAudioResource&)> by_id;
    std::function<NativeResolveResult<NativePlaylist>(const NativeResolveContext&,std::u16string_view)> playlist;
    std::function<NativeResolveResult<ResourceText>(const NativeResolveContext&,const NativeAudioResource&)> restore_link;
    std::function<NativeResolveResult<std::vector<NativeAudioResource>>(const NativeResolveContext&,std::u16string_view)> search;
    using ThumbnailConsumer=std::function<bool(std::span<const std::byte>)>;
    std::function<NativeResolveError(const NativeResolveContext&,const NativePlayResource&,const ThumbnailConsumer&)> thumbnail;
};
// Immutable while requests run. Provider operations may block and must run
// on a bounded worker, never the reactor. No provider, network or process
// access is performed by registration or matching itself.
class NativeResourceResolver final {
public:
    static constexpr std::size_t max_resolvers=64,max_input=16384,max_search_results=1000;
    [[nodiscard]] bool add(NativeResolver resolver){
        if(sealed_||resolvers_.size()>=max_resolvers||!valid_type(resolver.resolver_for)||
            find(resolver.resolver_for))return false;
        if(!resolver.resource&&!resolver.by_id&&!resolver.playlist&&!resolver.search&&!resolver.thumbnail)return false;
        if(resolver.match_resource&&!resolver.resource)return false;
        if(resolver.match_playlist&&!resolver.playlist)return false;
        resolvers_.push_back(std::move(resolver));return true;
    }
    [[nodiscard]] bool remove(std::u16string_view type){
        if(sealed_)return false;
        auto it=std::find_if(resolvers_.begin(),resolvers_.end(),[&](const auto& r){return r.resolver_for==type;});
        if(it==resolvers_.end())return false;
        resolvers_.erase(it);return true;
    }
    void seal()noexcept{sealed_=true;}
    [[nodiscard]] NativeResolveResult<NativePlayResource> load(const NativeResolveContext& c,
        std::u16string_view message,std::optional<std::u16string_view> type={})const{
        return from_link<NativePlayResource>(c,message,type,&NativeResolver::resource,&NativeResolver::match_resource);
    }
    [[nodiscard]] NativeResolveResult<NativePlaylist> load_playlist(const NativeResolveContext& c,
        std::u16string_view message,std::optional<std::u16string_view> type={})const{
        return from_link<NativePlaylist>(c,message,type,&NativeResolver::playlist,&NativeResolver::match_playlist);
    }
    [[nodiscard]] NativeResolveResult<NativePlayResource> load(const NativeResolveContext& c,
        const NativeAudioResource& resource)const{
        using R=NativeResolveResult<NativePlayResource>;
        if(!sealed_)return R::failure(NativeResolveError::unavailable);
        if(c.cancelled())return R::failure(NativeResolveError::cancelled);
        if(!valid_input(resource.resource_id))return R::failure(NativeResolveError::invalid);
        try{
            auto* r=find(resource.audio_type);
            if(!r||!r->by_id)return R::failure(NativeResolveError::unavailable);
            if(!c.admit)return R::failure(NativeResolveError::rejected);
            auto result=r->by_id(c,resource);
            return finish(c,std::move(result));
        }catch(...){return R::failure(NativeResolveError::internal_error);}
    }
    [[nodiscard]] NativeResolveResult<ResourceText> restore(const NativeResolveContext& c,const NativeAudioResource& resource)const{
        using R=NativeResolveResult<ResourceText>;
        if(!sealed_)return R::failure(NativeResolveError::unavailable);
        if(c.cancelled())return R::failure(NativeResolveError::cancelled);
        try{
            auto* r=find(resource.audio_type);
            if(!r||!r->restore_link)return R::failure(NativeResolveError::unavailable);
            return finish(c,r->restore_link(c,resource));
        }catch(...){return R::failure(NativeResolveError::internal_error);}
    }
    [[nodiscard]] NativeResolveResult<std::vector<NativeAudioResource>> search(
        const NativeResolveContext& c,std::u16string_view type,std::u16string_view query)const{
        using R=NativeResolveResult<std::vector<NativeAudioResource>>;
        if(!sealed_)return R::failure(NativeResolveError::unavailable);
        if(c.cancelled())return R::failure(NativeResolveError::cancelled);
        if(!valid_input(query))return R::failure(NativeResolveError::invalid);
        if(!c.admit)return R::failure(NativeResolveError::rejected);
        try{
            auto* r=find(type);
            if(!r||!r->search)return R::failure(NativeResolveError::unavailable);
            auto result=finish(c,r->search(c,query));
            if(result.ok()&&result.value->size()>max_search_results)return R::failure(NativeResolveError::rejected);
            return result;
        }catch(...){return R::failure(NativeResolveError::internal_error);}
    }
    [[nodiscard]] NativeResolveError thumbnail(const NativeResolveContext& c,const NativePlayResource& resource,
        const NativeResolver::ThumbnailConsumer& consumer)const{
        if(!sealed_)return NativeResolveError::unavailable;
        if(c.cancelled())return NativeResolveError::cancelled;
        if(!consumer||!c.admit)return NativeResolveError::rejected;
        try{
            auto* r=find(resource.resource.audio_type);
            if(!r||!r->thumbnail)return NativeResolveError::unavailable;
            auto status=r->thumbnail(c,resource,consumer);
        return c.cancelled()&&status!=NativeResolveError::cleanup_failed?NativeResolveError::cancelled:status;
        }catch(...){return NativeResolveError::internal_error;}
    }
private:
    std::vector<NativeResolver> resolvers_;
    bool sealed_=false;
    static bool valid_type(std::u16string_view type)noexcept{
        return !type.empty()&&type.size()<=64&&std::all_of(type.begin(),type.end(),[](auto c){
            return (c>=u'a'&&c<=u'z')||(c>=u'0'&&c<=u'9')||c==u'_'||c==u'-';});
    }
    static bool valid_input(std::u16string_view s)noexcept{
        return !s.empty()&&s.size()<=max_input&&s.find(u'\0')==s.npos&&
            std::any_of(s.begin(),s.end(),[](auto c){return c>u' ';});
    }
    [[nodiscard]] const NativeResolver* find(std::u16string_view type)const{
        if(type.size()>64)return nullptr;
        ResourceText normalized(type);
        for(auto& c:normalized)if(c>=u'A'&&c<=u'Z')c=static_cast<char16_t>(c+32);
        for(const auto& r:resolvers_)if(r.resolver_for==normalized)return &r;
        return nullptr;
    }
    template<class T>
    [[nodiscard]] static NativeResolveResult<T> finish(const NativeResolveContext& c,NativeResolveResult<T> r){
        using R=NativeResolveResult<T>;
        if(c.cancelled()&&r.error!=NativeResolveError::cleanup_failed)r.error=NativeResolveError::cancelled;
        if(r.error==NativeResolveError::none&&!r.value)return R::failure(NativeResolveError::internal_error);
        if(!r.ok()){
            if constexpr(std::is_same_v<T,NativePlayResource>){
                if(c.retain_failed_temporary&&r.value&&r.value->temporary_file)return r;
            }
            r.value.reset();
        }
        return r;
    }
    template<class T,class LoadMember,class MatchMember>
    [[nodiscard]] NativeResolveResult<T> from_link(const NativeResolveContext& c,std::u16string_view message,
        std::optional<std::u16string_view> type,LoadMember loader,MatchMember matcher)const{
        using R=NativeResolveResult<T>;
        if(!sealed_)return R::failure(NativeResolveError::unavailable);
        if(c.cancelled())return R::failure(NativeResolveError::cancelled);
        if(!valid_input(message))return R::failure(NativeResolveError::invalid);
        auto link=extract_native_bb_url(message);
        try{
            if(!valid_input(link)||!c.admit||!c.admit(link))return R::failure(NativeResolveError::rejected);
            if(type){
                auto* r=find(*type);
                if(!r||!(r->*loader))return R::failure(NativeResolveError::unavailable);
                return finish(c,(r->*loader)(c,link));
            }
            // Stable registration order. All Always matches may try; only
            // the first OnlyIfLast is used if no Always exists.
            std::vector<const NativeResolver*> always;
            const NativeResolver* fallback=nullptr;
            for(const auto& r:resolvers_){
                if(c.cancelled())return R::failure(NativeResolveError::cancelled);
                if(!(r.*loader)||!(r.*matcher))continue;
                auto certainty=(r.*matcher)(c,link);
                if(certainty==NativeMatchCertainty::always)always.push_back(&r);
                else if(certainty==NativeMatchCertainty::only_if_last&&!fallback)fallback=&r;
                else if(certainty!=NativeMatchCertainty::never&&certainty!=NativeMatchCertainty::only_if_last)
                    return R::failure(NativeResolveError::internal_error);
            }
            if(always.empty()&&fallback)always.push_back(fallback);
            NativeResolveError last=NativeResolveError::not_found;
            for(auto* r:always){
                if(c.cancelled())return R::failure(NativeResolveError::cancelled);
                auto result=finish(c,(r->*loader)(c,link));
                if(result.ok()||result.value)return result; // retained temporary custody must not be overwritten
                last=result.error;
                if(last!=NativeResolveError::not_found&&last!=NativeResolveError::provider_error)return result;
            }
            return R::failure(last);
        }catch(...){return R::failure(NativeResolveError::internal_error);}
    }
};
} // namespace mssv
