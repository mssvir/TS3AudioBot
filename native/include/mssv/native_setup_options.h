// TS3AudioBot contributors. Licensed under OSL-3.0.
// Managed Setup option compatibility; startup ownership remains external.
#pragma once
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <set>
namespace mssv {
struct NativeSetupOptions {
    std::optional<std::string> config,probe_database;
    bool skip_checks=false,hide_banner=false,non_interactive=false,no_llgc=false,stats_disabled=false,
         stats_example=false,version=false,probe_pcm_gain=false,probe_opus_encoder=false,help=false;
    bool interactive()const noexcept{return !non_interactive;}
    bool send_stats()const noexcept{return !stats_disabled;}
};
enum class NativeSetupMode {service,help,version,database_probe,stats_example,pcm_probe,opus_probe};
enum class NativeSetupExit:int {ok=0,malformed_arguments=1,libopus_error=2,ffmpeg_error=3,pcm_gain_error=4,opus_encoder_error=5};
inline NativeSetupMode native_setup_mode(const NativeSetupOptions& s)noexcept{
    if(s.help)return NativeSetupMode::help;
    if(s.version)return NativeSetupMode::version;
    if(s.probe_database)return NativeSetupMode::database_probe;
    if(s.stats_example)return NativeSetupMode::stats_example;
    if(s.probe_pcm_gain)return NativeSetupMode::pcm_probe;
    if(s.probe_opus_encoder)return NativeSetupMode::opus_probe;
    return NativeSetupMode::service;
}
inline std::optional<NativeSetupOptions> native_parse_setup(std::span<const std::string_view> args){
    if(args.size()>128)return {};
    NativeSetupOptions out;std::set<std::string_view> seen;
    for(std::size_t i=0;i<args.size();++i){
        auto arg=args[i];if(arg.size()>4096||arg.find('\0')!=arg.npos)return {};
        auto eq=arg.find('=');auto key=arg.substr(0,eq);
        if(key=="-c")key="--config";else if(key=="-V")key="--version";else if(key=="-h")key="--help";
        if(!seen.insert(key).second)return {};
        if(key=="--config"||key=="--probe-database"){
            auto value=eq==arg.npos?(i+1<args.size()?args[++i]:std::string_view{}):arg.substr(eq+1);
            if(value.empty()||value.size()>4096||value.find('\0')!=value.npos||(eq==arg.npos&&value.starts_with("-")))return {};
            (key=="--config"?out.config:out.probe_database)=std::string(value);continue;
        }
        if(eq!=arg.npos)return {};
        if(key=="--skip-checks")out.skip_checks=true;
        else if(key=="--hide-banner")out.hide_banner=true;
        else if(key=="--non-interactive")out.non_interactive=true;
        else if(key=="--no-llgc")out.no_llgc=true; // accepted; native runtime has no GC
        else if(key=="--stats-disabled")out.stats_disabled=true;
        else if(key=="--stats-example")out.stats_example=true;
        else if(key=="--version")out.version=true;
        else if(key=="--probe-pcm-gain")out.probe_pcm_gain=true;
        else if(key=="--probe-opus-encoder")out.probe_opus_encoder=true;
        else if(key=="--help")out.help=true;
        else return {};
    }
    return out;
}
inline constexpr std::string_view native_setup_help=
    "Usage: TS3AudioBot [--config FILE] [--skip-checks] [--hide-banner]\n"
    "  --non-interactive --stats-disabled --stats-example --version\n"
    "  --probe-database FILE --probe-pcm-gain --probe-opus-encoder\n";
} // namespace mssv
