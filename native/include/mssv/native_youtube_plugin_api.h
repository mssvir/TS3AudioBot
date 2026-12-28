// Licensed under OSL-3.0. Same-release C++20 YouTube provider module ABI.
// The core daemon owns workers, queue authorization and decoder lifetime.
#pragma once
#include "mssv/native_resolver_jobs.h"

namespace mssv {
using NativeYoutubePlaybackPrepare=std::function<audio::PreparedMediaFile(std::stop_token,std::chrono::steady_clock::time_point)>;
class NativeYoutubePlugin {
public:
    virtual ~NativeYoutubePlugin()=default;
    [[nodiscard]] virtual std::shared_ptr<const NativeResourceResolver> registry()const=0;
    [[nodiscard]] virtual std::function<bool(std::u16string_view)> admission()const=0;
    [[nodiscard]] virtual NativeYoutubePlaybackPrepare playback_prepare(NativeAudioResource resource)const=0;
    [[nodiscard]] virtual NativeResolverAudioLoad resolver_load()const=0;
};
inline constexpr std::uint32_t native_youtube_plugin_abi=1;
inline constexpr std::size_t native_youtube_plugin_profile_limit=65536;
struct NativeYoutubePluginApi {
    std::uint32_t abi,size;
    NativeYoutubePlugin* (*create)(const char*,std::size_t)noexcept;
    void (*destroy)(NativeYoutubePlugin*)noexcept;
};
using NativeYoutubePluginEntry=const NativeYoutubePluginApi* (*)()noexcept;
inline constexpr char native_youtube_plugin_symbol[]="mssv_youtube_plugin_v1";
}
