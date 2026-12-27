// Licensed under OSL-3.0. R125 bounded HLS playlist admission.
// Pure parser: no network or thread ownership.
#pragma once
#include "mssv/native_remote_media.h"
#include <charconv>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mssv::audio {
class NativeLiveHlsManifest final {
public:
    static constexpr std::size_t manifest_limit=64*1024,line_limit=2048,segment_limit=64,variant_limit=16;
    enum class Container {mpeg_ts,fragmented_mp4};
    struct Variant {std::string url;unsigned bandwidth;};
    struct Segment {
        std::string url,init_url;
        std::uint64_t sequence,discontinuity;
        unsigned duration_ms;
        Container container;
    };
    struct Playlist {
        std::vector<Variant> variants;
        std::vector<Segment> segments;
        unsigned target_seconds=0;
        bool end=false;
    };
    // Same independently pinned origin and directory policy as R123.
    // Relative child paths only; redirects are a separate transport decision.
    [[nodiscard]] static std::optional<NativeLiveHlsManifest> admit(
        std::string_view root,std::string_view host,std::string_view ip)
    {
        if(!root.ends_with(".m3u8")||!NativeRemoteMedia::admitted_https_path(root,host,ip))return {};
        return NativeLiveHlsManifest(std::string(root.substr(0,root.find_last_of('/')+1)),
            std::string(host),std::string(ip));
    }
    [[nodiscard]] std::optional<Playlist> parse(std::string_view url,std::string_view body)const
    {
        if(!url.starts_with(directory_)||!url.ends_with(".m3u8")||
            !NativeRemoteMedia::admitted_https_path(url,host_,ip_)||
            body.empty()||body.size()>manifest_limit)return {};
        Playlist out;
        bool first=true,master=false,media=false,version=false,sequence_seen=false,
            disc_seen=false,independent=false,pending_disc=false,pending_map=false;
        std::uint64_t sequence=0,disc=0;
        std::optional<unsigned> duration,bandwidth;
        std::string init;
        while(!body.empty()){
            const auto nl=body.find('\n');
            auto line=body.substr(0,nl);
            body=nl==body.npos?std::string_view{}:body.substr(nl+1);
            if(line.ends_with('\r'))line.remove_suffix(1);
            if(line.size()>line_limit||!std::ranges::all_of(line,[](unsigned char c){return c>=32&&c<127;}))return {};
            if(first){first=false;if(line!="#EXTM3U")return {};continue;}
            if(line.empty())continue;
            if(out.end)return {};
            if(bandwidth){
                auto child=resolve(url,line,".m3u8");
                if(!child||out.variants.size()==variant_limit)return {};
                for(const auto& v:out.variants)if(v.url==*child)return {};
                out.variants.push_back({std::move(*child),*bandwidth});bandwidth.reset();continue;
            }
            if(duration){
                const auto kind=init.empty()?Container::mpeg_ts:Container::fragmented_mp4;
                auto child=resolve(url,line,kind==Container::mpeg_ts?".ts":".m4s");
                if(!child&&kind==Container::fragmented_mp4)child=resolve(url,line,".mp4");
                if(!child||out.segments.size()==segment_limit||
                    sequence==std::numeric_limits<std::uint64_t>::max())return {};
                out.segments.push_back({std::move(*child),init,sequence++,disc,*duration,kind});
                duration.reset();pending_disc=false;pending_map=false;continue;
            }
            if(line.starts_with("#EXT-X-VERSION:")){
                auto n=number<unsigned>(line.substr(15));
                if(version||master||media||!n||!*n||*n>7)return {};
                version=true;
            }else if(line=="#EXT-X-INDEPENDENT-SEGMENTS"){
                if(independent||master||media)return {};
                independent=true;
            }else if(line.starts_with("#EXT-X-STREAM-INF:")){
                if(media)return {};
                master=true;bandwidth=variant_bandwidth(line.substr(18));
                if(!bandwidth)return {};
            }else{
                if(master)return {};
                media=true;
                if(line.starts_with("#EXT-X-TARGETDURATION:")){
                    auto n=number<unsigned>(line.substr(22));
                    if(out.target_seconds||!out.segments.empty()||!n||!*n||*n>60)return {};
                    out.target_seconds=*n;
                }else if(line.starts_with("#EXT-X-MEDIA-SEQUENCE:")){
                    auto n=number<std::uint64_t>(line.substr(22));
                    if(sequence_seen||!out.segments.empty()||pending_disc||pending_map||!n)return {};
                    sequence_seen=true;sequence=*n;
                }else if(line.starts_with("#EXT-X-DISCONTINUITY-SEQUENCE:")){
                    auto n=number<std::uint64_t>(line.substr(30));
                    if(disc_seen||!out.segments.empty()||pending_disc||pending_map||!n)return {};
                    disc_seen=true;disc=*n;
                }else if(line=="#EXT-X-DISCONTINUITY"){
                    if(pending_disc||pending_map||disc==std::numeric_limits<std::uint64_t>::max())return {};
                    ++disc;pending_disc=true;
                }else if(line.starts_with("#EXT-X-MAP:URI=\"")&&line.size()>17&&line.ends_with('"')){
                    auto next=resolve(url,line.substr(16,line.size()-17),".mp4");
                    if(!next||pending_map||(!out.segments.empty()&&*next!=init&&!pending_disc))return {};
                    init=std::move(*next);pending_map=true;
                }else if(line.starts_with("#EXTINF:")){
                    const auto value=line.substr(8);const auto comma=value.find(',');
                    if(comma==value.npos||!out.target_seconds)return {};
                    duration=milliseconds(value.substr(0,comma));
                    if(!duration||(*duration+500u)/1000u>out.target_seconds)return {};
                }else if(line=="#EXT-X-ENDLIST"){
                    if(out.segments.empty()||pending_disc||pending_map)return {};
                    out.end=true;
                }else return {}; // keys, byte ranges, external renditions and unknown tags fail closed
            }
        }
        if(bandwidth||duration||pending_disc||pending_map)return {};
        if(master){
            if(out.variants.empty())return {};
        }else if(!out.target_seconds||out.segments.empty())return {};
        return out;
    }
private:
    NativeLiveHlsManifest(std::string dir,std::string host,std::string ip)
        :directory_(std::move(dir)),host_(std::move(host)),ip_(std::move(ip)){}
    std::optional<std::string> resolve(std::string_view parent,std::string_view uri,std::string_view suffix)const
    {
        if(uri.empty()||uri.starts_with('/')||!uri.ends_with(suffix))return {};
        auto full=std::string(parent.substr(0,parent.find_last_of('/')+1))+std::string(uri);
        if(!full.starts_with(directory_)||!NativeRemoteMedia::admitted_https_path(full,host_,ip_))return {};
        return full;
    }
    template<class T> static std::optional<T> number(std::string_view s)
    {
        if(s.empty())return {};
        T value{};const auto r=std::from_chars(s.data(),s.data()+s.size(),value);
        if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())return {};
        return value;
    }
    static std::optional<unsigned> milliseconds(std::string_view s)
    {
        const auto dot=s.find('.');
        auto whole=number<unsigned>(s.substr(0,dot));
        if(!whole||*whole>60)return {};
        unsigned result=*whole*1000;
        if(dot!=s.npos){
            const auto frac=s.substr(dot+1);
            auto n=number<unsigned>(frac);
            if(!n||frac.size()>6)return {};
            for(std::size_t i=frac.size();i<6;++i)*n*=10;
            result+=(*n+999)/1000;
        }
        if(!result||result>60000)return {};
        return result;
    }
    // Narrow multiplexed variants: BANDWIDTH required; CODECS and
    // AVERAGE-BANDWIDTH accepted as metadata, no external rendition groups.
    static std::optional<unsigned> variant_bandwidth(std::string_view s)
    {
        std::optional<unsigned> bandwidth;
        bool codecs=false,average=false;
        while(!s.empty()){
            const auto eq=s.find('=');
            if(eq==s.npos)return {};
            const auto key=s.substr(0,eq);s.remove_prefix(eq+1);
            if(s.empty())return {};
            if(key=="CODECS"){
                if(codecs||!s.starts_with('"'))return {};
                const auto end=s.find('"',1);
                if(end==s.npos||end==1)return {};
                const auto value=s.substr(1,end-1);
                if(!std::ranges::all_of(value,[](char c){return
                    (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c==','||c=='-';}))return {};
                codecs=true;s.remove_prefix(end+1);
            }else{
                const auto comma=s.find(',');
                auto n=number<unsigned>(s.substr(0,comma));
                if(!n||!*n||*n>100000000)return {};
                if(key=="BANDWIDTH"&&!bandwidth)bandwidth=*n;
                else if(key=="AVERAGE-BANDWIDTH"&&!average)average=true;
                else return {};
                s=comma==s.npos?std::string_view{}:s.substr(comma);
            }
            if(s.empty())break;
            if(!s.starts_with(','))return {};
            s.remove_prefix(1);if(s.empty())return {};
        }
        return bandwidth;
    }
    const std::string directory_,host_,ip_;
};
}
