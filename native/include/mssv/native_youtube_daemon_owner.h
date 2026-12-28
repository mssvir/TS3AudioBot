// Licensed under OSL-3.0. Private startup-only YouTube provider owner.
#pragma once
#include "mssv/native_ytdl_trusted_launch.h"
#include "mssv/native_youtube_http.h"
#include "mssv/native_resolver_jobs.h"

namespace mssv {
struct NativeYoutubeOwnerPlan {
    static constexpr std::size_t max_bytes=65536;
    NativeYtdlFilePin helper,program;
    std::optional<NativeYtdlFilePin> interpreter;
    std::vector<NativeYtdlFilePin> dependencies;
    NativeYtdlSandboxProfile sandbox;
    std::vector<NativeYoutubeHttp::Pin> media;

    [[nodiscard]] static std::optional<NativeYoutubeOwnerPlan> parse(std::string_view input){
        auto document=NativeJsonParser::parse(input,{max_bytes,4096,8,4096});if(!document)return {};
        const auto* root=std::get_if<NativeJson::Object>(&document->value);
        if(!root)return {};
        const auto* version=document->member("version");
        if(!version)return {};
        const auto* unsigned_version=std::get_if<std::uint64_t>(&version->value);
        const auto* signed_version=std::get_if<std::int64_t>(&version->value);
        const auto schema=unsigned_version?*unsigned_version:signed_version&&*signed_version>=0?static_cast<std::uint64_t>(*signed_version):0;
        if(schema<1||schema>4||root->size()!=8+schema)return {};
        NativeYoutubeOwnerPlan out;
        if(!file(document->member("helper"),out.helper)||!file(document->member("program"),out.program))return {};
        const auto* python=document->member("python");if(!python)return {};
        if(!std::holds_alternative<std::nullptr_t>(python->value)){
            NativeYtdlFilePin pin;if(!file(python,pin))return {};
            out.interpreter=std::move(pin);
        }
        const auto* deps=array(document->member("dependencies"),ytdl_sandbox_detail::max_reads);
        const auto* reads=array(document->member("read_paths"),ytdl_sandbox_detail::max_reads);
        const auto* execs=array(document->member("executables"),ytdl_sandbox_detail::max_execs);
        const auto* endpoints=array(document->member("egress_pins"),ytdl_sandbox_detail::max_pins);
        const auto* media=array(document->member("media_pins"),NativeYoutubeHttp::max_pins);
        if(!deps||!reads||!execs||!endpoints||!media||endpoints->empty()||media->empty())return {};
        for(const auto& row:*deps){NativeYtdlFilePin dependency;if(!file(&row,dependency))return {};out.dependencies.push_back(std::move(dependency));}
        for(const auto& row:*reads){auto path=text(&row);if(!path||!ytdl_sandbox_detail::runtime_read_path(*path))return {};out.sandbox.read_paths.push_back(*path);}
        for(const auto& row:*execs){auto path=text(&row);if(!path||!ytdl_sandbox_detail::runtime_exec_path(*path))return {};out.sandbox.executable_dependencies.push_back(*path);}
        if(schema>=2){
            const auto* node=document->member("node_runtime");if(!node)return {};
            if(!std::holds_alternative<std::nullptr_t>(node->value)){
                auto path=text(node);
                if(!path||!ytdl_sandbox_detail::node_runtime_path(*path)||
                    std::ranges::find(out.sandbox.executable_dependencies,*path)==out.sandbox.executable_dependencies.end()||
                    !std::ranges::any_of(out.dependencies,[&](const auto& file){return file.path==*path;}))return {};
                out.sandbox.node_runtime=*path;
            }
        }
        if(schema>=3){
            const auto* cookie=document->member("cookie_file");if(!cookie)return {};
            if(!std::holds_alternative<std::nullptr_t>(cookie->value)){
                auto path=text(cookie);if(!path||!ytdl_sandbox_detail::cookie_source_path(*path))return {};
                out.sandbox.cookie_file=*path;
            }
        }
        if(schema==4){
            const auto* proxy=document->member("upstream_proxy_port");if(!proxy)return {};
            if(!std::holds_alternative<std::nullptr_t>(proxy->value)){
                const auto* u=std::get_if<std::uint64_t>(&proxy->value);
                const auto* s=std::get_if<std::int64_t>(&proxy->value);
                const auto port=u?*u:s&&*s>0?static_cast<std::uint64_t>(*s):0;
                if(!port||port>65535)return {};
                out.sandbox.upstream_proxy_port=static_cast<std::uint16_t>(port);
            }
        }
        for(const auto& row:*endpoints){NativeYtdlEgressPin pin;if(!endpoint(row,pin))return {};out.sandbox.pins.push_back(std::move(pin));}
        for(const auto& row:*media){NativeYoutubeHttp::Pin pin;if(!endpoint(row,pin))return {};out.media.push_back(std::move(pin));}
        auto pins=ytdl_sandbox_detail::admitted_pins(out.sandbox.pins);
        if(!pins||!pins->contains("www.youtube.com")||!NativeYoutubeHttp::admit(out.media)||
            !std::ranges::any_of(out.media,[](const auto& pin){return pin.host.ends_with(".googlevideo.com");}))return {};
        return out;
    }
private:
    static const std::string* text(const NativeJson* value)noexcept{
        if(!value)return nullptr;
        auto str=std::get_if<std::string>(&value->value);
        return str&&!str->empty()&&str->size()<=4096&&str->find('\0')==str->npos?str:nullptr;
    }
    static const NativeJson::Array* array(const NativeJson* value,std::size_t cap)noexcept{
        if(!value)return nullptr;
        auto rows=std::get_if<NativeJson::Array>(&value->value);
        return rows&&rows->size()<=cap?rows:nullptr;
    }
    static bool file(const NativeJson* value,NativeYtdlFilePin& out){
        const auto* object=value?std::get_if<NativeJson::Object>(&value->value):nullptr;
        if(!object||object->size()!=2)return false;
        auto path=text(value->member("path")),sha=text(value->member("sha256"));
        if(!path||!sha||!ytdl_sandbox_detail::normalized_path(*path)||sha->size()!=64||
            !std::ranges::all_of(*sha,[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))return false;
        out={*path,*sha};return true;
    }
    template<class Pin>static bool endpoint(const NativeJson& row,Pin& out){
        const auto* object=std::get_if<NativeJson::Object>(&row.value);
        if(!object||object->size()!=2)return false;
        auto host=text(row.member("host")),ip=text(row.member("ipv4"));
        if(!host||!ip||!native_https_dns_host(*host)||!native_public_ipv4(*ip))return false;
        out={*host,*ip};return true;
    }
};

// Owner manifest is admitted before creating transport/media workers. Every
// invocation uses a fresh canonical ID and the same pinned sandbox backend.
class NativeYoutubeDaemonOwner final {
    const std::shared_ptr<const NativeYoutubeHttp> http_;
    const NativeYtdlMetadataBackend backend_;
    const std::shared_ptr<const NativeResourceResolver> registry_;
    NativeYoutubeDaemonOwner(std::shared_ptr<const NativeYoutubeHttp> http,NativeYtdlMetadataBackend backend,
        std::shared_ptr<const NativeResourceResolver> registry)
        :http_(std::move(http)),backend_(std::move(backend)),registry_(std::move(registry)){}
public:
    [[nodiscard]] static std::shared_ptr<const NativeYoutubeDaemonOwner> load(std::string_view input){
        auto plan=NativeYoutubeOwnerPlan::parse(input);if(!plan)return {};
        auto http=NativeYoutubeHttp::admit(plan->media,plan->sandbox.upstream_proxy_port);if(!http)return {};
        auto launch=NativeYtdlTrustedLaunch::admit(plan->program,plan->interpreter,plan->dependencies,plan->helper,std::move(plan->sandbox));
        auto backend=NativeYtdlTrustedLaunch::metadata_backend(std::move(launch),NativeYoutubeHttp::thumbnail_callback(http),
            [http](auto uri){return http->admitted_audio_uri(uri);});
        if(!backend)return {};
        auto registry=std::make_shared<NativeResourceResolver>();
        if(!backend->register_with(*registry))return {};
        registry->seal();
        return std::shared_ptr<const NativeYoutubeDaemonOwner>(new NativeYoutubeDaemonOwner(std::move(http),std::move(*backend),std::move(registry)));
    }
    [[nodiscard]] std::shared_ptr<const NativeResourceResolver> registry()const noexcept{return registry_;}
    [[nodiscard]] std::shared_ptr<const NativeYoutubeHttp> http()const noexcept{return http_;}
    [[nodiscard]] std::function<bool(std::u16string_view)> admission()const{
        return [http=http_](std::u16string_view url){
            if(url==u"https://www.youtube.com/"||http->admitted_uri(url))return true;
            if(url.starts_with(u"https://www.youtube.com/watch?v="))
                return provider_detail::video_id(url.substr(std::u16string_view(u"https://www.youtube.com/watch?v=").size()));
            if(url.starts_with(u"https://www.youtube.com/playlist?list="))
                return provider_detail::slug(url.substr(std::u16string_view(u"https://www.youtube.com/playlist?list=").size()),256);
            if(url.starts_with(u"https://youtu.be/"))return provider_detail::video_id(url.substr(17));
            return false;
        };
    }
    [[nodiscard]] NativeYoutubeHttp::PlaybackPrepare playback_prepare(NativeAudioResource resource)const{
        return NativeYoutubeHttp::playback_prepare(http_,backend_,std::move(resource),admission());
    }
    [[nodiscard]] NativeResolverAudioPrepare resolver_prepare()const{
        return [http=http_](const NativeResolveContext& c,const NativePlayResource& resource){return http->prepare_resolved(c,resource);};
    }
    [[nodiscard]] NativeResolverAudioLoad resolver_load()const{
        return [http=http_,backend=backend_](const NativeResolveContext& c,const NativeAudioResource& resource){
            using Result=NativeResolveResult<NativeResolvedMedia>;
            auto prepared=http->resolve_audio(backend,c,resource);
            if(!prepared.ok())return Result::failure(prepared.error);
            return Result::success({std::move(prepared.resource),std::move(prepared.song_info),
                {std::move(prepared.media.input),prepared.media.format,0}});
        };
    }
};
}
