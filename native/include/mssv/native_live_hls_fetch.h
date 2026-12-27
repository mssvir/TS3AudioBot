// Licensed under OSL-3.0. R125 worker-side pinned HLS transfers.
// One bounded operation per caller; no dedicated network thread.
#pragma once
#include "mssv/native_live_hls_manifest.h"
#include "mssv/native_live_hls_payload.h"

namespace mssv::audio {
class NativeLiveHlsFetch final {
public:
    using Hls=NativeLiveHlsManifest;
    using Payload=NativeLiveHlsPayload;
    using Clock=NativeRemoteMedia::Clock;
    using E=NativeWebError;
    using Fetch=NativeRemoteMedia::Fetch;
    using Stream=std::function<NativeWebResponse(const NativeWebRequest&,
        const NativeWebWrapper::Resolve&,const std::atomic_bool*,const NativeWebWrapper::BodySink&)>;
    static constexpr unsigned max_redirects=3;
    struct Prepared {
        Payload::Result init{FfmpegDescriptor{},Payload::Kind::mp4_init,0,E::none};
        Payload::Result media{FfmpegDescriptor{},Payload::Kind::mpeg_ts,0,E::invalid};
        E error=E::invalid;
        long status=0;
        [[nodiscard]] bool ok()const noexcept{return media.ok()&&error==E::none;}
    };
    [[nodiscard]] static std::optional<NativeLiveHlsFetch> admit(
        std::string_view root,std::string_view host,std::string_view ip)
    {
        if(!Hls::admit(root,host,ip))return {};
        return NativeLiveHlsFetch(std::string(root.substr(0,root.find_last_of('/')+1)),
            std::string(host),std::string(ip));
    }
    [[nodiscard]] NativeWebResponse manifest(std::string_view url,std::stop_token stop,
        Clock::time_point deadline,const Fetch& fetch=NativeWebWrapper::send)const
    {
        if(!fetch)return {E::invalid};
        auto response=follow(url,Class::manifest,Hls::manifest_limit,stop,deadline,fetch);
        if(response.error!=E::none)return response;
        if(response.body.empty()||response.body.size()>Hls::manifest_limit)return {E::invalid};
        const auto mime=std::string_view(response.content_type).substr(0,response.content_type.find(';'));
        if(!equal(mime,"application/vnd.apple.mpegurl")&&!equal(mime,"application/x-mpegurl")&&
            !equal(mime,"audio/mpegurl")&&!equal(mime,"audio/x-mpegurl"))return {E::invalid};
        return response;
    }

    // include_init is selected by the serialized decoder owner when it
    // needs a new initialization section. All requested URLs are admitted
    // before the first transfer. An absent init is NOT a decoder reset.
    [[nodiscard]] Prepared segment(const Hls::Segment& spec,bool include_init,
        std::stop_token stop,Clock::time_point deadline,const Stream& stream=direct_stream)const
    {
        if(!stream)return failed(E::invalid);
        const bool ts=spec.container==Hls::Container::mpeg_ts;
        if(ts){
            if(include_init||!spec.init_url.empty()||!allowed(spec.url,Class::ts))return failed(E::denied);
        }else if(spec.container!=Hls::Container::fragmented_mp4||
            !allowed(spec.url,Class::fragment)||!allowed(spec.init_url,Class::init))return failed(E::denied);
        Prepared out;
        if(include_init){
            auto init=payload(spec.init_url,Class::init,Payload::Kind::mp4_init,stop,deadline,stream);
            if(!init.result.ok())return failed(init.result.error,init.status);
            out.init=std::move(init.result);
        }
        auto media=payload(spec.url,ts?Class::ts:Class::fragment,
            ts?Payload::Kind::mpeg_ts:Payload::Kind::mp4_fragment,stop,deadline,stream);
        if(!media.result.ok())return failed(media.result.error,media.status);
        if(stop.stop_requested())return failed(E::cancelled);
        if(Clock::now()>=deadline)return failed(E::timeout);
        out.media=std::move(media.result);out.error=E::none;out.status=200;
        return out;
    }
private:
    enum class Class {manifest,ts,init,fragment};
    struct Part {Payload::Result result;long status;};
    NativeLiveHlsFetch(std::string dir,std::string host,std::string ip)
        :directory_(std::move(dir)),host_(std::move(host)),ip_(std::move(ip)){}
    static NativeWebResponse direct_stream(const NativeWebRequest& r,const NativeWebWrapper::Resolve& resolve,
        const std::atomic_bool* cancel,const NativeWebWrapper::BodySink& sink)
    {return NativeWebWrapper::send_stream(r,resolve,cancel,sink);}
    static std::string_view parent(std::string_view url)noexcept
    {return url.substr(0,url.find_last_of('/')+1);}
    bool allowed(std::string_view url,Class kind)const
    {
        if(!url.starts_with(directory_)||!NativeRemoteMedia::admitted_https_path(url,host_,ip_))return false;
        switch(kind){
        case Class::manifest:return url.ends_with(".m3u8");
        case Class::ts:return url.ends_with(".ts");
        case Class::init:return url.ends_with(".mp4");
        case Class::fragment:return url.ends_with(".m4s")||url.ends_with(".mp4");
        }
        return false;
    }
    static bool equal(std::string_view a,std::string_view b)noexcept
    {
        return std::ranges::equal(a,b,[](unsigned char x,unsigned char y){return (x>='A'&&x<='Z'?x+32:x)==y;});
    }
    static bool redirect_status(long code)noexcept
    {return code==301||code==302||code==303||code==307||code==308;}
    // Redirects are explicit, bounded and re-admitted. Keep the same
    // directory so relative playlist URI resolution is unchanged.
    template<class Get>
    NativeWebResponse follow(std::string_view requested,Class kind,std::size_t cap,std::stop_token stop,
        Clock::time_point deadline,const Get& get)const
    {
        if(!allowed(requested,kind))return {E::denied};
        std::atomic_bool cancelled{false};
        const std::stop_callback callback(stop,[&]{cancelled.store(true,std::memory_order_relaxed);});
        const NativeWebWrapper::Resolve resolve=[this](std::string_view host,unsigned port,std::string_view scheme)
            ->std::optional<std::string>{
            if(host!=host_||port!=443||scheme!="https")return {};
            return ip_;
        };
        std::array<std::string,max_redirects+1> visited;
        visited[0]=requested;
        for(unsigned hop=0;hop<=max_redirects;++hop){
            if(stop.stop_requested())return {E::cancelled};
            const auto remain=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
            if(remain<=0)return {E::timeout};
            NativeWebRequest req{};req.url=visited[hop];req.timeout_ms=static_cast<long>(std::min<std::int64_t>(remain,15000));
            req.max_body=cap;req.max_redirects=0;req.capture_redirect=true;
            req.headers.emplace_back("Accept-Encoding","identity");
            auto response=get(req,resolve,&cancelled);
            if(stop.stop_requested())return {E::cancelled};
            if(Clock::now()>=deadline)return {E::timeout};
            if(response.error==E::redirect){
                if(hop==max_redirects||!redirect_status(response.status)||!response.redirect_location||
                    !response.body.empty()||!allowed(*response.redirect_location,kind)||
                    parent(*response.redirect_location)!=parent(requested))return {E::denied,response.status};
                for(unsigned i=0;i<=hop;++i)
                    if(visited[i]==*response.redirect_location)return {E::denied,response.status};
                visited[hop+1]=std::move(*response.redirect_location);continue;
            }
            if(response.error!=E::none)return response;
            if(response.status!=200)return {E::status,response.status};
            if(response.body.size()>cap)return {E::too_large,response.status};
            return response;
        }
        return {E::denied};
    }
    Part payload(std::string_view url,Class cls,Payload::Kind kind,std::stop_token stop,
        Clock::time_point deadline,const Stream& stream)const
    {
        Payload pending(kind);
        if(pending.error()!=E::none)return {{FfmpegDescriptor{},kind,0,pending.error()},0};
        const NativeWebWrapper::BodySink sink=[&](std::span<const char> bytes){
            return pending.append(bytes,stop,deadline);
        };
        const auto get=[&](const NativeWebRequest& req,const NativeWebWrapper::Resolve& resolve,
            const std::atomic_bool* cancel)->NativeWebResponse{
            if(pending.size()!=0||pending.error()!=E::none)return {E::denied};
            auto r=stream(req,resolve,cancel,sink);
            if(pending.error()!=E::none)return {pending.error(),r.status};
            // A redirect/error must never have reached the media sink.
            if(r.error==E::redirect&&pending.size()!=0)return {E::denied,r.status};
            if(!r.body.empty())return {E::invalid,r.status};
            return r;
        };
        auto response=follow(url,cls,pending.cap(),stop,deadline,get);
        if(response.error!=E::none)return {{FfmpegDescriptor{},kind,0,response.error},response.status};
        return {pending.finish(response.content_type,stop,deadline),response.status};
    }
    static Prepared failed(E e,long status=0)noexcept
    {
        Prepared out;out.error=e;out.status=status;return out;
    }
    const std::string directory_,host_,ip_;
};
}
