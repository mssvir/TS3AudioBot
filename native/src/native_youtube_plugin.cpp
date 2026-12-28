// Licensed under OSL-3.0. Optional same-release YouTube provider module.
#include "mssv/native_youtube_daemon_owner.h"
#include "mssv/native_youtube_plugin_api.h"

namespace {
class YoutubePlugin final : public mssv::NativeYoutubePlugin {
    std::shared_ptr<const mssv::NativeYoutubeDaemonOwner> owner_;
public:
    explicit YoutubePlugin(std::shared_ptr<const mssv::NativeYoutubeDaemonOwner> owner):owner_(std::move(owner)){}
    std::shared_ptr<const mssv::NativeResourceResolver> registry()const override{return owner_->registry();}
    std::function<bool(std::u16string_view)> admission()const override{return owner_->admission();}
    mssv::NativeYoutubePlaybackPrepare playback_prepare(mssv::NativeAudioResource resource)const override{
        return owner_->playback_prepare(std::move(resource));
    }
    mssv::NativeResolverAudioLoad resolver_load()const override{return owner_->resolver_load();}
};
mssv::NativeYoutubePlugin* create(const char* bytes,std::size_t size)noexcept{
    try{
        if(!bytes||!size||size>mssv::native_youtube_plugin_profile_limit)return nullptr;
        auto owner=mssv::NativeYoutubeDaemonOwner::load({bytes,size});
        return owner?new YoutubePlugin(std::move(owner)):nullptr;
    }catch(...){return nullptr;}
}
void destroy(mssv::NativeYoutubePlugin* plugin)noexcept{delete plugin;}
}
extern "C" const mssv::NativeYoutubePluginApi* mssv_youtube_plugin_v1()noexcept{
    static const mssv::NativeYoutubePluginApi api{mssv::native_youtube_plugin_abi,sizeof(mssv::NativeYoutubePluginApi),create,destroy};
    return &api;
}
