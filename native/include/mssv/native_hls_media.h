// Licensed under OSL-3.0. Finite, pinned, unencrypted HLS MPEG-TS audio.
// Worker-only; FFmpeg sees a sealed descriptor, never a manifest or URL.
#pragma once
#include "mssv/native_remote_media.h"
#include <limits>

namespace mssv::audio {
class NativeHlsMedia final {
public:
    using Clock=NativeRemoteMedia::Clock;
    using Fetch=NativeRemoteMedia::Fetch;
    using E=NativeWebError;
    static constexpr std::size_t manifest_limit=64*1024,segment_limit=1024*1024;
    static constexpr std::size_t total_limit=4*1024*1024,max_segments=32;
    static constexpr auto max_wait=std::chrono::seconds{15};
    struct Segment {std::string url;std::uint64_t sequence;unsigned duration_ms;};
    struct Manifest {std::vector<Segment> segments;unsigned duration_ms=0;};
    struct Prepared {
        FfmpegDescriptor input{};
        E error=E::invalid;
        [[nodiscard]] bool ok()const noexcept{return input&&error==E::none;}
    };
    [[nodiscard]] static std::optional<NativeHlsMedia> admit_profile(std::string_view source)
    {
        if(!source.starts_with("hls "))return {};
        source.remove_prefix(4);
        const auto first=source.find(' ');
        if(first==source.npos)return {};
        const auto url=source.substr(0,first);source.remove_prefix(first+1);
        const auto second=source.find(' ');
        if(second==source.npos)return {};
        const auto host=source.substr(0,second),ip=source.substr(second+1);
        if(!url.ends_with(".m3u8")||!NativeRemoteMedia::admitted_https_path(url,host,ip))return {};
        return NativeHlsMedia(std::string(url),std::string(host),std::string(ip));
    }
    // A conservative media-playlist subset. No master/variant playlists,
    // keys, maps, byte ranges, discontinuities, variables or unknown tags.
    // Relative TS paths must remain under the approved manifest directory.
    [[nodiscard]] std::optional<Manifest> parse(std::string_view body)const
    {
        const auto directory=std::string_view(url_).substr(0,url_.find_last_of('/')+1);
        return parse_finite(body,[&](std::string_view line)->std::optional<std::string>{
            if(!line.ends_with(".ts")||line.starts_with('/')||line.find(':')!=line.npos)return {};
            auto url=std::string(directory)+std::string(line);
            if(!NativeRemoteMedia::admitted_https_path(url,host_,ip_))return {};
            return url;
        });
    }

    // Shared strict media-playlist grammar. The owning provider supplies its
    // URI admission callback; every segment is resolved before any fetch.
    template<class AdmitSegment>
    [[nodiscard]] static std::optional<Manifest> parse_finite(std::string_view body,AdmitSegment&& admit_segment,
        std::size_t segment_cap=max_segments,std::size_t line_cap=2048,unsigned fractional_digits=3,
        bool independent_segments=false)
    {
        if(!segment_cap||segment_cap>256||line_cap>8192||fractional_digits<3||fractional_digits>6)return {};
        if(body.empty()||body.size()>manifest_limit)return {};
        Manifest out;
        bool first=true,end=false,sequence_seen=false,version_seen=false,vod_seen=false,independent_seen=false;
        unsigned target=0;
        std::uint64_t sequence=0;
        std::optional<unsigned> duration;
        while(!body.empty()){
            const auto nl=body.find('\n');
            auto line=body.substr(0,nl);
            body=nl==body.npos?std::string_view{}:body.substr(nl+1);
            if(line.ends_with('\r'))line.remove_suffix(1);
            if(line.size()>line_cap||!std::ranges::all_of(line,[](unsigned char c){return c>=32&&c<127;}))return {};
            if(first){first=false;if(line!="#EXTM3U")return {};continue;}
            if(line.empty())continue;
            if(end)return {};
            if(line.starts_with("#EXT-X-TARGETDURATION:")){
                if(target||!out.segments.empty()||duration)return {};
                auto n=number<unsigned>(line.substr(22));
                if(!n||!*n||*n>60)return {};
                target=*n;
            }else if(line.starts_with("#EXT-X-MEDIA-SEQUENCE:")){
                if(sequence_seen||!out.segments.empty()||duration)return {};
                auto n=number<std::uint64_t>(line.substr(22));
                if(!n||*n>std::numeric_limits<std::uint64_t>::max()-segment_cap)return {};
                sequence_seen=true;sequence=*n;
            }else if(line.starts_with("#EXT-X-VERSION:")){
                if(version_seen||!out.segments.empty()||duration)return {};
                auto n=number<unsigned>(line.substr(15));
                if(!n||!*n||*n>7)return {};
                version_seen=true;
            }else if(line=="#EXT-X-PLAYLIST-TYPE:VOD"){
                if(vod_seen||!out.segments.empty()||duration)return {};
                vod_seen=true;
            }else if(independent_segments&&line=="#EXT-X-INDEPENDENT-SEGMENTS"){
                if(independent_seen||!out.segments.empty()||duration)return {};
                independent_seen=true;
            }else if(line.starts_with("#EXTINF:")){
                if(duration||!target)return {};
                auto value=line.substr(8);
                const auto comma=value.find(',');
                if(comma==value.npos)return {};
                duration=parse_duration(value.substr(0,comma),fractional_digits);
                if(!duration||(fractional_digits==3?*duration>target*1000u:(*duration+500u)/1000u>target))return {};
            }else if(line=="#EXT-X-ENDLIST"){
                if(duration||out.segments.empty())return {};
                end=true;
            }else if(line.starts_with("#EXT")||line.starts_with("#")){
                // Reject unknown tags, including URI-bearing extensions.
                return {};
            }else{
                if(!duration||out.segments.size()>=segment_cap||*duration>600000u-out.duration_ms)return {};
                auto url=admit_segment(line);if(!url)return {};
                out.duration_ms+=*duration;
                out.segments.push_back({std::move(*url),sequence++,*duration});
                duration.reset();
            }
        }
        if(!end||duration||!target||out.segments.empty())return {};
        return out;
    }
    // Entire manifest validated before any segment GET. Each segment is
    // fetched serially on one existing worker, within one absolute budget.
    // No named scratch file, and no partial descriptor escapes on failure.
    [[nodiscard]] Prepared prepare(std::stop_token stop,Clock::time_point deadline,
        const Fetch& fetch=NativeWebWrapper::send)const
    {
        if(!fetch)return failed(E::invalid);
        const auto limit=std::min(deadline,Clock::now()+max_wait);
        std::atomic_bool cancelled{false};
        const std::stop_callback callback(stop,[&]{cancelled.store(true,std::memory_order_relaxed);});
        const NativeWebWrapper::Resolve resolve=[this](std::string_view host,unsigned port,std::string_view scheme)
            ->std::optional<std::string>{
            if(host!=host_||port!=443||scheme!="https")return {};
            return ip_;
        };
        const auto get=[&](const std::string& url,std::size_t cap)->NativeWebResponse{
            if(stop.stop_requested())return {E::cancelled};
            const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(limit-Clock::now()).count();
            if(remaining<=0)return {E::timeout};
            NativeWebRequest req{};req.url=url;req.timeout_ms=static_cast<long>(remaining);
            req.max_body=cap;req.max_redirects=0;
            auto response=fetch(req,resolve,&cancelled);
            if(stop.stop_requested())return {E::cancelled};
            if(Clock::now()>=limit)return {E::timeout};
            if(response.error!=E::none)return response;
            if(response.status!=200)return {E::status};
            if(response.body.size()>cap)return {E::too_large};
            return response;
        };
        return prepare_finite(url_,stop,limit,get,[this](std::string_view manifest){return parse(manifest);});
    }

    // Common bounded transfer/descriptor path. A provider-specific GET
    // function MUST re-admit each actual request and pin its endpoint.
    template<class Get,class Parse>
    [[nodiscard]] static Prepared prepare_finite(std::string_view url,std::stop_token stop,Clock::time_point limit,
        Get&& get,Parse&& parse,std::size_t byte_cap=total_limit,std::size_t per_segment=segment_limit)
    {
        if(!byte_cap||byte_cap>NativeRemoteMedia::max_sealed_bytes||!per_segment||per_segment>byte_cap)return failed(E::invalid);
        if(stop.stop_requested())return failed(E::cancelled);
        if(Clock::now()>=limit)return failed(E::timeout);
        auto response=get(std::string(url),manifest_limit);
        if(response.error!=E::none)return failed(response.error);
        if(response.status!=200)return failed(E::status);
        if(response.body.size()>manifest_limit)return failed(E::too_large);
        auto mime=std::string_view(response.content_type);
        mime=mime.substr(0,mime.find(';'));
        if(!mime_equals(mime,"application/vnd.apple.mpegurl")&&!mime_equals(mime,"application/x-mpegurl")&&
            !mime_equals(mime,"audio/mpegurl")&&!mime_equals(mime,"audio/x-mpegurl"))return failed(E::invalid);
        auto manifest=parse(response.body);
        if(!manifest||manifest->segments.empty())return failed(E::invalid);
        response=NativeWebResponse{}; // Release manifest body before segment fetch.
        FfmpegDescriptor scratch(static_cast<int>(syscall(SYS_memfd_create,"mssv-hls-ts",MFD_CLOEXEC|MFD_ALLOW_SEALING)));
        if(!scratch)return failed(E::network);
        std::size_t total=0;
        for(const auto& segment:manifest->segments){
            if(byte_cap-total<188)return failed(E::too_large);
            const auto cap=std::min(per_segment,byte_cap-total);
            auto part=get(segment.url,cap);
            if(part.error!=E::none)return failed(part.error);
            if(part.status!=200)return failed(E::status);
            if(part.body.size()>cap)return failed(E::too_large);
            auto type=std::string_view(part.content_type);
            type=type.substr(0,type.find(';'));
            if((!mime_equals(type,"video/mp2t")&&!mime_equals(type,"audio/mp2t"))||!ts_packets(part.body))return failed(E::invalid);
            for(std::size_t offset=0;offset<part.body.size();){
                if(stop.stop_requested())return failed(E::cancelled);
                if(Clock::now()>=limit)return failed(E::timeout);
                const auto n=::write(scratch.get(),part.body.data()+offset,part.body.size()-offset);
                if(n<0&&errno==EINTR)continue;
                if(n<=0)return failed(E::network);
                offset+=static_cast<std::size_t>(n);
            }
            total+=part.body.size();
        }
        if(fcntl(scratch.get(),F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL)<0)
            return failed(E::network);
        const auto proc="/proc/self/fd/"+std::to_string(scratch.get());
        FfmpegDescriptor input(::open(proc.c_str(),O_RDONLY|O_CLOEXEC));
        if(input&&input.get()<3)input=FfmpegDescriptor(fcntl(input.get(),F_DUPFD_CLOEXEC,3));
        if(!input)return failed(E::network);
        if(stop.stop_requested())return failed(E::cancelled);
        if(Clock::now()>=limit)return failed(E::timeout);
        return {std::move(input),E::none};
    }
private:
    NativeHlsMedia(std::string url,std::string host,std::string ip)
        :url_(std::move(url)),host_(std::move(host)),ip_(std::move(ip)){}
    template<class T>
    static std::optional<T> number(std::string_view value)noexcept
    {
        if(value.empty())return {};
        T n{};const auto r=std::from_chars(value.data(),value.data()+value.size(),n);
        if(r.ec!=std::errc{}||r.ptr!=value.data()+value.size())return {};
        return n;
    }
    static std::optional<unsigned> parse_duration(std::string_view value,unsigned fractional_digits)noexcept
    {
        const auto dot=value.find('.');
        auto whole=number<unsigned>(value.substr(0,dot));
        if(!whole||*whole>60)return {};
        unsigned ms=*whole*1000;
        if(dot!=value.npos){
            auto fraction=value.substr(dot+1);
            auto n=number<unsigned>(fraction);
            if(!n||fraction.size()>fractional_digits)return {};
            unsigned scaled=*n;
            for(std::size_t i=fraction.size();i<6;++i)scaled*=10;
            ms+=(scaled+999)/1000; // conservative rounding for sub-ms durations
        }
        if(!ms||ms>60000)return {};
        return ms;
    }
    static bool ts_packets(std::string_view bytes)noexcept
    {
        if(bytes.size()<188||bytes.size()%188)return false;
        for(std::size_t i=0;i<bytes.size();i+=188)
            if(static_cast<unsigned char>(bytes[i])!=0x47)return false;
        return true;
    }
    static bool mime_equals(std::string_view value,std::string_view expected)noexcept{
        return std::ranges::equal(value,expected,[](unsigned char a,unsigned char b){
            if(a>='A'&&a<='Z')a=static_cast<unsigned char>(a+('a'-'A'));
            return a==b;
        });
    }
    static Prepared failed(E e)noexcept{return {FfmpegDescriptor{},e};}
    const std::string url_,host_,ip_;
};
}
