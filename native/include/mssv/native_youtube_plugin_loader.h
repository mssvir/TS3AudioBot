// Licensed under OSL-3.0. Explicit pinned optional provider module loader.
#pragma once
#include "mssv/native_youtube_plugin_api.h"
#include "mssv/native_pinned_session_library.h"
#include "mssv/native_json.h"

namespace mssv {
class NativeYoutubePluginHandle final : public std::enable_shared_from_this<NativeYoutubePluginHandle> {
    NativeVerifiedSessionImage image_;
    void* module_=nullptr;
    const NativeYoutubePluginApi* api_=nullptr;
    NativeYoutubePlugin* plugin_=nullptr;
    explicit NativeYoutubePluginHandle(NativeVerifiedSessionImage image):image_(std::move(image)){}

    template<class Callback> struct Retained {
        // Reverse destruction releases the module-managed callable first.
        std::shared_ptr<const NativeYoutubePluginHandle> owner;
        Callback callback;
        template<class...Args> auto operator()(Args&&... args)const{
            return callback(std::forward<Args>(args)...);
        }
    };
    template<class Callback> Callback retain(Callback callback)const{
        if(!callback)return {};
        return Retained<Callback>{shared_from_this(),std::move(callback)};
    }
public:
    static constexpr std::size_t max_module_manifest_bytes=8192;
    static constexpr std::size_t max_profile_bytes=native_youtube_plugin_profile_limit;
    NativeYoutubePluginHandle(const NativeYoutubePluginHandle&)=delete;
    NativeYoutubePluginHandle& operator=(const NativeYoutubePluginHandle&)=delete;
    ~NativeYoutubePluginHandle(){
        if(plugin_)api_->destroy(plugin_);
        if(module_)dlclose(module_);
    }

    [[nodiscard]] static std::shared_ptr<const NativeYoutubePluginHandle> load(std::string_view manifest,std::string_view profile){
        if(manifest.empty()||manifest.size()>max_module_manifest_bytes||profile.empty()||profile.size()>max_profile_bytes)return {};
        auto json=NativeJsonParser::parse(manifest,{max_module_manifest_bytes,16,3,4096});if(!json)return {};
        const auto* object=std::get_if<NativeJson::Object>(&json->value);
        const auto* path_value=json->member("path"),*hash_value=json->member("sha256");
        if(!object||object->size()!=2||!path_value||!hash_value)return {};
        const auto* path=std::get_if<std::string>(&path_value->value),*hash=std::get_if<std::string>(&hash_value->value);
        if(!path||!hash||!path->ends_with("/mssv_native_youtube_plugin.so")||hash->size()!=64||
            !std::ranges::all_of(*hash,[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');})||
            !native_pinned_detail::immutable_system_parents(*path))return {};
        auto image=NativeVerifiedSessionImage::open(*path,*hash,true);if(!image)return {};
        struct stat held{},named{};
        if(fstat(image->fd(),&held)!=0||lstat(path->c_str(),&named)!=0||!native_pinned_detail::same(held,named)||
            (held.st_mode&(S_ISUID|S_ISGID)))return {};
        auto owner=std::shared_ptr<NativeYoutubePluginHandle>(new NativeYoutubePluginHandle(std::move(*image)));
        const auto descriptor="/proc/self/fd/"+std::to_string(owner->image_.fd());
        owner->module_=dlopen(descriptor.c_str(),RTLD_NOW|RTLD_LOCAL);
        if(!owner->module_||!owner->image_.unchanged())return {};
        const auto entry=reinterpret_cast<NativeYoutubePluginEntry>(dlsym(owner->module_,native_youtube_plugin_symbol));
        if(!entry)return {};
        owner->api_=entry();
        if(!owner->api_||owner->api_->abi!=native_youtube_plugin_abi||owner->api_->size!=sizeof(NativeYoutubePluginApi)||
            !owner->api_->create||!owner->api_->destroy)return {};
        owner->plugin_=owner->api_->create(profile.data(),profile.size());
        if(!owner->plugin_)return {};
        if(!owner->plugin_->registry()||!owner->plugin_->admission()||!owner->plugin_->resolver_load())return {};
        return owner;
    }
    [[nodiscard]] std::shared_ptr<const NativeResourceResolver> registry()const{
        auto registry=plugin_->registry();if(!registry)return {};
        struct KeptRegistry {
            std::shared_ptr<const NativeYoutubePluginHandle> owner;
            std::shared_ptr<const NativeResourceResolver> value;
        };
        auto kept=std::make_shared<KeptRegistry>(KeptRegistry{shared_from_this(),std::move(registry)});
        return std::shared_ptr<const NativeResourceResolver>(kept,kept->value.get());
    }
    [[nodiscard]] auto admission()const{return retain(plugin_->admission());}
    [[nodiscard]] NativeYoutubePlaybackPrepare playback_prepare(NativeAudioResource resource)const{
        return retain(plugin_->playback_prepare(std::move(resource)));
    }
    [[nodiscard]] NativeResolverAudioLoad resolver_load()const{return retain(plugin_->resolver_load());}
};
}
