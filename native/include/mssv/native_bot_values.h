// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
#include <cstdint>
namespace mssv {
namespace bot_paths {
inline constexpr std::string_view playlists="playlists",avatars="avatars",music="music",
    core_config="ts3audiobot.toml",bot_config="bot.toml",search_result="tab_searchresult";
}
inline constexpr std::int64_t max_image_stream_size=10'000'000,max_image_dimension=10'000;
inline constexpr std::string_view under_development="This feature is unstable and might change";
struct NativeLocalStr {
    std::string str;
    std::string_view text()const noexcept{return str;}
};
class NativeAudioBotException:public std::exception {
    std::optional<std::string> localized_,plain_;
    std::exception_ptr inner_,custom_;
public:
    explicit NativeAudioBotException(std::exception_ptr inner={}):inner_(std::move(inner)){}
    explicit NativeAudioBotException(std::string text,std::exception_ptr inner={}):localized_(std::move(text)),inner_(std::move(inner)){}
    NativeAudioBotException& set_localized(std::string text){localized_=std::move(text);return *this;}
    NativeAudioBotException& set_plain(std::string text){plain_=std::move(text);return *this;}
    void set_custom_inner(std::exception_ptr e)noexcept{custom_=std::move(e);}
    const std::exception_ptr& inner()const noexcept{return inner_;}
    const std::exception_ptr& custom_inner()const noexcept{return custom_;}
    const char* what()const noexcept override{return localized_?localized_->c_str():plain_?plain_->c_str():"";}
};
struct NativeCreateFileSettings {
    std::optional<std::vector<std::string>> admin_uids;
    bool overwrite_if_exists=false;
};
}
