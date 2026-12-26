// Licensed under OSL-3.0. Named local playlists read on one service worker.
#pragma once
#include "mssv/native_local_media.h"
#include "mssv/native_playlist_store.h"
#include "mssv/native_resolver_jobs.h"

namespace mssv::ts {
using LocalPlaylistJobs=NativeResolverJobs<1,32>;
inline constexpr std::u16string_view local_playlist_resolver=u"local-playlist";

[[nodiscard]] inline std::shared_ptr<const NativeResourceResolver> make_local_playlist_resolver(
    std::shared_ptr<const NativePlaylistStore> store)
{
    if(!store||!store->ready())return {};
    auto resolver=std::make_shared<NativeResourceResolver>();
    NativeResolver provider;
    provider.resolver_for=local_playlist_resolver;
    provider.playlist=[store=std::move(store)](const NativeResolveContext& context,std::u16string_view name){
        using Result=NativeResolveResult<NativePlaylist>;
        if(context.cancelled())return Result::failure(NativeResolveError::cancelled);
        const auto id=native_utf16_to_utf8(name);
        if(!id||!native_config_io_detail::name_ok(*id))return Result::failure(NativeResolveError::invalid);
        auto stored=store->read(*id);
        if(!stored.list)return Result::failure(stored.status==NativeConfigIo::missing?
            NativeResolveError::not_found:NativeResolveError::provider_error);
        if(!stored.list->size())return Result::failure(NativeResolveError::not_found);

        NativePlaylist local;
        for(const auto& item:stored.list->items()){
            if(context.cancelled())return Result::failure(NativeResolveError::cancelled);
            const auto& resource=item.resource;
            auto path=native_utf16_to_utf8(resource.resource_id);
            if((resource.audio_type!=u"local"&&resource.audio_type!=u"media")||
                !path||!audio::LocalMediaFile::parse(*path))return Result::failure(NativeResolveError::rejected);
            // Only the admitted relative path survives. Provider metadata
            // and stored identity never authorize a decoder or a reply.
            NativePlaylistItem next{{resource.resource_id,{},u"local",{}},{}};
            if(local.add(std::move(next))!=PlaylistEdit::ok)return Result::failure(NativeResolveError::invalid);
        }
        return Result::success(std::move(local));
    };
    if(!resolver->add(std::move(provider)))return {};
    resolver->seal();
    return resolver;
}
}
