// Licensed under OSL-3.0. Explicitly pinned finite HTTPS audio admission.
// Worker-only adapter; no automatic DNS or FFmpeg network I/O.
#pragma once
#include "mssv/native_ffmpeg_process.h"
#include "mssv/native_web_wrapper.h"
#include <fcntl.h>
#include <linux/memfd.h>
#include <stop_token>
#include <sys/syscall.h>

namespace mssv::audio {
class NativeRemoteMedia final {
public:
    using Clock=std::chrono::steady_clock;
    using Fetch=std::function<NativeWebResponse(const NativeWebRequest&,
        const NativeWebWrapper::Resolve&,const std::atomic_bool*)>;
    static constexpr std::size_t max_bytes=4*1024*1024;
    static constexpr std::size_t max_sealed_bytes=16*1024*1024;
    static constexpr auto max_wait=std::chrono::seconds{15};
    struct Prepared {
        FfmpegDescriptor input{};
        FfmpegFileFormat format=FfmpegFileFormat::wav;
        NativeWebError error=NativeWebError::invalid;
        [[nodiscard]] bool ok()const noexcept{return input&&error==NativeWebError::none;}
    };

    // All three values are supplied by the trusted launcher, never by a
    // chat command. Exact lowercase DNS host and explicit public IPv4 pin.
    [[nodiscard]] static bool admitted_https_path(
        std::string_view url,std::string_view host,std::string_view ip)
    {
        if(url.size()>2048||!valid_host(host)||!public_ipv4(ip))return false;
        const auto origin="https://"+std::string(host)+"/";
        if(!url.starts_with(origin))return false;
        auto path=url.substr(origin.size());
        for(;;){
            const auto slash=path.find('/');
            const auto part=path.substr(0,slash);
            if(part.empty()||part=="."||part==".."||
                !std::ranges::all_of(part,[](char c){return
                    (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
                    c=='-'||c=='_'||c=='.'||c=='~';}))return false;
            if(slash==path.npos)break;
            path.remove_prefix(slash+1);
        }
        return true;
    }
    [[nodiscard]] static std::optional<NativeRemoteMedia> admit(
        std::string_view url,std::string_view host,std::string_view ip)
    {
        if(!admitted_https_path(url,host,ip))return {};
        auto format=url.ends_with(".wav")?std::optional{FfmpegFileFormat::wav}:
            url.ends_with(".mp3")?std::optional{FfmpegFileFormat::mp3}:
            url.ends_with(".flac")?std::optional{FfmpegFileFormat::flac}:
            url.ends_with(".ogg")?std::optional{FfmpegFileFormat::ogg}:std::nullopt;
        if(!format)return {};
        return NativeRemoteMedia(std::string(url),std::string(host),std::string(ip),*format);
    }

    // Exact private startup field: remote URL HOST IPV4. No quoting,
    // shell expansion, optional fields or fallback to other transports.
    [[nodiscard]] static std::optional<NativeRemoteMedia> admit_profile(std::string_view source)
    {
        constexpr std::string_view prefix="remote ";
        if(!source.starts_with(prefix))return {};
        source.remove_prefix(prefix.size());
        const auto first=source.find(' ');
        if(first==source.npos)return {};
        const auto url=source.substr(0,first);
        source.remove_prefix(first+1);
        const auto second=source.find(' ');
        if(second==source.npos)return {};
        const auto host=source.substr(0,second);
        const auto ip=source.substr(second+1);
        return admit(url,host,ip);
    }
    [[nodiscard]] FfmpegFileFormat format()const noexcept{return format_;}
    [[nodiscard]] const std::string& url()const noexcept{return url_;}
    [[nodiscard]] const std::string& host()const noexcept{return host_;}
    [[nodiscard]] const std::string& ip()const noexcept{return ip_;}
    [[nodiscard]] Prepared prepare(std::stop_token stop,Clock::time_point deadline,
        const Fetch& fetch=NativeWebWrapper::send)const
    {return prepare(url_,stop,deadline,fetch);}

    // Invoke on a bounded existing worker after curl_global_init; the
    // injected fetch is a trusted test/adapter seam, not a user callback.
    // The returned sealed, read-only descriptor starts at byte zero and
    // can enter start_file_media; the decoder never receives the URL.
    [[nodiscard]] Prepared prepare(std::string_view requested,std::stop_token stop,
        Clock::time_point deadline,const Fetch& fetch=NativeWebWrapper::send)const
    {
        using E=NativeWebError;
        if(requested!=url_||!fetch)return {FfmpegDescriptor{},format_,E::denied};
        const auto limit=std::min(deadline,Clock::now()+max_wait);
        const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(limit-Clock::now()).count();
        if(stop.stop_requested())return {FfmpegDescriptor{},format_,E::cancelled};
        if(remaining<=0)return {FfmpegDescriptor{},format_,E::timeout};
        std::atomic_bool cancelled{false};
        const std::stop_callback callback(stop,[&]{cancelled.store(true,std::memory_order_relaxed);});
        NativeWebRequest request{};
        request.url=url_;request.timeout_ms=static_cast<long>(remaining);
        request.max_body=max_bytes;request.max_redirects=0;
        const NativeWebWrapper::Resolve resolve=[this](std::string_view host,unsigned port,std::string_view scheme)
            ->std::optional<std::string>{
            if(host!=host_||port!=443||scheme!="https")return {};
            return ip_;
        };
        auto response=fetch(request,resolve,&cancelled);
        if(stop.stop_requested())return {FfmpegDescriptor{},format_,E::cancelled};
        if(Clock::now()>=limit)return {FfmpegDescriptor{},format_,E::timeout};
        if(response.error!=E::none)return {FfmpegDescriptor{},format_,response.error};
        if(response.status!=200)return {FfmpegDescriptor{},format_,E::status};
        if(response.body.size()>max_bytes)return {FfmpegDescriptor{},format_,E::too_large};
        if(!matches(response.content_type,response.body))return {FfmpegDescriptor{},format_,E::invalid};
        return seal_payload(response.body,format_,stop,limit);
    }

    // Shared custody boundary for a caller-validated, bounded media response.
    // No pathname can escape the worker; the decoder gets read-only stdin.
    [[nodiscard]] static Prepared seal_payload(std::string_view bytes,FfmpegFileFormat format,
        std::stop_token stop,Clock::time_point limit){
        using E=NativeWebError;
        if(stop.stop_requested())return {FfmpegDescriptor{},format,E::cancelled};
        if(Clock::now()>=limit)return {FfmpegDescriptor{},format,E::timeout};
        if(bytes.empty())return {FfmpegDescriptor{},format,E::invalid};
        if(bytes.size()>max_sealed_bytes)return {FfmpegDescriptor{},format,E::too_large};
        // No named scratch file or cleanup path. Sealing precedes opening
        // a read-only file description for the process-session ABI.
        FfmpegDescriptor scratch(static_cast<int>(syscall(SYS_memfd_create,"mssv-remote-audio",
            MFD_CLOEXEC|MFD_ALLOW_SEALING)));
        if(!scratch)return {FfmpegDescriptor{},format,E::network};
        std::size_t offset=0;
        while(offset<bytes.size()){
            if(stop.stop_requested())return {FfmpegDescriptor{},format,E::cancelled};
            if(Clock::now()>=limit)return {FfmpegDescriptor{},format,E::timeout};
            const auto n=::write(scratch.get(),bytes.data()+offset,bytes.size()-offset);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return {FfmpegDescriptor{},format,E::network};
            offset+=static_cast<std::size_t>(n);
        }
        if(fcntl(scratch.get(),F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL)<0)
            return {FfmpegDescriptor{},format,E::network};
        const auto proc="/proc/self/fd/"+std::to_string(scratch.get());
        FfmpegDescriptor input(::open(proc.c_str(),O_RDONLY|O_CLOEXEC));
        if(input&&input.get()<3)input=FfmpegDescriptor(fcntl(input.get(),F_DUPFD_CLOEXEC,3));
        if(!input)return {FfmpegDescriptor{},format,E::network};
        if(stop.stop_requested())return {FfmpegDescriptor{},format,E::cancelled};
        if(Clock::now()>=limit)return {FfmpegDescriptor{},format,E::timeout};
        return {std::move(input),format,E::none};
    }
private:
    NativeRemoteMedia(std::string url,std::string host,std::string ip,FfmpegFileFormat format)
        :url_(std::move(url)),host_(std::move(host)),ip_(std::move(ip)),format_(format){}
    static bool valid_host(std::string_view host)noexcept
    {
        if(host.empty()||host.size()>253||host.find('.')==host.npos)return false;
        for(;;){
            const auto dot=host.find('.');
            const auto label=host.substr(0,dot);
            if(label.empty()||label.size()>63||label.front()=='-'||label.back()=='-'||
                !std::ranges::all_of(label,[](char c){return
                    (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-';}))return false;
            if(dot==host.npos)return std::ranges::all_of(label,[](char c){return c>='a'&&c<='z';});
            host.remove_prefix(dot+1);
        }
    }
    static bool public_ipv4(std::string_view ip)
    {
        if(ip.empty()||ip.size()>15||ip.find('\0')!=ip.npos)return false;
        std::array<unsigned char,4> a{};
        const std::string text(ip);
        if(inet_pton(AF_INET,text.c_str(),a.data())!=1)return false;
        // Conservative initial policy; exclude special-use, private,
        // loopback, link-local, carrier NAT, benchmark and multicast blocks.
        return a[0]!=0&&a[0]!=10&&a[0]!=127&&a[0]<224&&
            !(a[0]==100&&a[1]>=64&&a[1]<=127)&&!(a[0]==169&&a[1]==254)&&
            !(a[0]==172&&a[1]>=16&&a[1]<=31)&&
            !(a[0]==192&&(a[1]==0||a[1]==168||(a[1]==88&&a[2]==99)))&&
            !(a[0]==198&&(a[1]==18||a[1]==19||(a[1]==51&&a[2]==100)))&&
            !(a[0]==203&&a[1]==0&&a[2]==113);
    }
    bool matches(std::string_view mime,std::string_view bytes)const noexcept
    {
        mime=mime.substr(0,mime.find(';'));
        switch(format_){
        case FfmpegFileFormat::wav:return (mime=="audio/wav"||mime=="audio/x-wav")&&
            bytes.size()>=12&&bytes.starts_with("RIFF")&&bytes.substr(8,4)=="WAVE";
        case FfmpegFileFormat::mp3:return mime=="audio/mpeg"&&bytes.size()>=4&&
            (bytes.starts_with("ID3")||(static_cast<unsigned char>(bytes[0])==0xff&&
                (static_cast<unsigned char>(bytes[1])&0xe0)==0xe0));
        case FfmpegFileFormat::flac:return (mime=="audio/flac"||mime=="audio/x-flac")&&bytes.starts_with("fLaC");
        case FfmpegFileFormat::ogg:return (mime=="audio/ogg"||mime=="application/ogg")&&bytes.starts_with("OggS");
        case FfmpegFileFormat::m4a:case FfmpegFileFormat::webm:return false; // YouTube-specific admission owns these.
        }
        return false;
    }
    const std::string url_,host_,ip_;
    const FfmpegFileFormat format_;
};
}
