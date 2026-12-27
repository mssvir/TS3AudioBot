// Licensed under OSL-3.0. Worker-only pinned native YouTube asset requests.
// Metadata extraction and descendant process egress are separate boundaries.
#pragma once
#include "mssv/native_remote_media.h"
#include "mssv/native_hls_media.h"
#include "mssv/native_ytdl_backend.h"
#include <charconv>
#include <map>

namespace mssv {
class NativeYoutubeHttp final {
public:
    using Media=audio::NativeRemoteMedia;
    using Format=audio::FfmpegFileFormat;
    using E=NativeWebError;
    using Clock=Media::Clock;
    using Fetch=Media::Fetch;
    struct Pin{std::string host,ipv4;};
    static constexpr std::size_t max_pins=64,max_thumbnail=512*1024,max_audio=Media::max_sealed_bytes;
    struct ResolvedAudio {
        NativeResolveError error=NativeResolveError::unavailable;
        Media::Prepared media;
        NativeAudioResource resource;
        std::optional<NativeSongInfo> song_info;
        [[nodiscard]] bool ok()const noexcept{return error==NativeResolveError::none&&media.ok();}
    };
private:
    enum class Asset { audio,thumbnail,manifest,segment };
    std::map<std::string,std::string,std::less<>> pins_;
    std::uint16_t upstream_proxy_port_;
    explicit NativeYoutubeHttp(std::map<std::string,std::string,std::less<>> pins,std::uint16_t proxy_port)
        :pins_(std::move(pins)),upstream_proxy_port_(proxy_port){}

    static bool media_host(std::string_view host)noexcept{
        return host.ends_with(".googlevideo.com")&&host.size()>std::string_view(".googlevideo.com").size();
    }
    static std::optional<std::string_view> authority(std::string_view url)noexcept{
        if(url.size()>8192||!url.starts_with("https://")||
            !std::ranges::all_of(url,[](unsigned char c){return c>0x20&&c<0x7f&&c!='\\'&&c!='#';}))return {};
        url.remove_prefix(8);
        const auto slash=url.find('/');if(slash==url.npos||slash==0)return {};
        const auto host=url.substr(0,slash);
        if(host.find_first_of("@:%?[]")!=host.npos)return {};
        return host;
    }
    static bool direct_path(std::string_view url,std::string_view host)noexcept{
        const auto path=url.substr(8+host.size());
        constexpr std::string_view prefix="/videoplayback?";
        return media_host(host)&&path.starts_with(prefix)&&path.size()>prefix.size();
    }
    // Signed query is never modified. If the extractor supplies a literal
    // expiry, reject duplicate, malformed or already expired timestamps.
    // An absent expiry has no reusable cache meaning; each job resolves fresh.
    static bool current_expiry(std::string_view url)noexcept{
        const auto start=url.find('?');
        bool seen=false;
        const auto accept=[&](std::string_view value){
            if(seen||value.empty())return false;
            seen=true;std::uint64_t stamp=0;
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),stamp);
            const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            return parsed.ec==std::errc{}&&parsed.ptr==value.data()+value.size()&&now>=0&&stamp>static_cast<std::uint64_t>(now);
        };
        const auto slash=url.find('/',8);
        if(slash==url.npos)return false;
        auto path=url.substr(slash+1,start==url.npos?url.npos:start-slash-1);
        while(!path.empty()){
            const auto end=path.find('/');auto field=path.substr(0,end);
            if(field=="expire"){
                if(end==path.npos)return false;
                path.remove_prefix(end+1);
                const auto next=path.find('/');
                if(!accept(path.substr(0,next)))return false;
                if(next==path.npos)break;
                path.remove_prefix(next+1);
                continue;
            }
            if(end==path.npos)break;
            path.remove_prefix(end+1);
        }
        if(start==url.npos)return true;
        auto query=url.substr(start+1);
        while(!query.empty()){
            const auto amp=query.find('&');auto field=query.substr(0,amp);auto eq=field.find('=');
            if(field.substr(0,eq)=="expire"){
                if(eq==field.npos||!accept(field.substr(eq+1)))return false;
            }
            if(amp==query.npos)break;
            query.remove_prefix(amp+1);
        }
        return true;
    }
    static bool safe_signed_path(std::string_view path)noexcept{
        path=path.substr(0,path.find('?'));
        if(!path.starts_with('/')||path.find("//")!=path.npos)return false;
        const auto hex=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;};
        for(std::size_t i=0;i<path.size();++i){
            if(path[i]=='%'){
                if(i+2>=path.size())return false;
                const int hi=hex(path[i+1]),lo=hex(path[i+2]);
                if(hi<0||lo<0)return false;
                const int decoded=hi*16+lo;
                if(decoded<=32||decoded>=127||decoded=='.'||decoded=='/'||decoded=='\\'||decoded=='%'||decoded=='?'||decoded=='#'||decoded==';')return false;
                i+=2;
            }else if(path[i]==';')return false;
        }
        while(!path.empty()){
            path.remove_prefix(1);const auto end=path.find('/');
            const auto field=path.substr(0,end);
            if(field=="."||field=="..")return false;
            if(end==path.npos)break;
            path.remove_prefix(end);
        }
        return true;
    }
    static bool manifest_path(std::string_view url,std::string_view host)noexcept{
        if(host!="manifest.googlevideo.com")return false;
        const auto path=url.substr(8+host.size());
        constexpr std::string_view prefix="/api/manifest/hls_playlist/";
        return path.starts_with(prefix)&&path.size()>prefix.size()&&path[prefix.size()]!='?'&&safe_signed_path(path);
    }
    static bool segment_path(std::string_view url,std::string_view host)noexcept{
        if(!media_host(host))return false;
        const auto path=url.substr(8+host.size());
        return (direct_path(url,host)||(path.starts_with("/videoplayback/")&&path.size()>15))&&safe_signed_path(path);
    }
    static bool thumbnail_path(std::string_view url,std::string_view host)noexcept{
        if(host!="i.ytimg.com")return false;
        auto path=url.substr(8+host.size());
        if(!path.starts_with("/vi/")||!path.ends_with("/mqdefault.jpg")||path.size()!=29)return false;
        auto id=path.substr(4,11);
        return std::ranges::all_of(id,[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||
            (c>='0'&&c<='9')||c=='-'||c=='_';});
    }
    static bool asset_path(std::string_view url,std::string_view host,Asset kind)noexcept{
        switch(kind){
        case Asset::audio:return direct_path(url,host)&&current_expiry(url);
        case Asset::thumbnail:return thumbnail_path(url,host);
        case Asset::manifest:return manifest_path(url,host)&&current_expiry(url);
        case Asset::segment:return segment_path(url,host)&&current_expiry(url);
        }
        return false;
    }
    static bool read_at(int fd,std::size_t offset,std::span<char> bytes)noexcept{
        std::size_t done=0;
        while(done<bytes.size()){
            const auto n=pread(fd,bytes.data()+done,bytes.size()-done,static_cast<off_t>(offset+done));
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return false;
            done+=static_cast<std::size_t>(n);
        }
        return true;
    }
    static std::optional<Format> audio_format(std::string_view mime,int fd,std::size_t total)noexcept{
        std::array<char,16> initial{};
        const auto count=std::min(total,initial.size());
        if(!count||!read_at(fd,0,std::span(initial).first(count)))return {};
        const std::string_view bytes(initial.data(),count);
        mime=mime.substr(0,mime.find(';'));
        const auto type=[&](std::string_view expected){
            return std::ranges::equal(mime,expected,[](unsigned char a,unsigned char b){return (a>='A'&&a<='Z'?a+32:a)==b;});
        };
        if((type("audio/mp4")||type("audio/x-m4a")||type("video/mp4")||type("audio/3gpp")||type("video/3gpp"))&&
            bytes.size()>=16&&bytes.substr(4,4)=="ftyp"){
            std::uint32_t size=0;
            for(unsigned i=0;i<4;++i)size=(size<<8)|static_cast<unsigned char>(bytes[i]);
            if(size>=16&&size<=total)return Format::m4a;
        }
        if((type("audio/webm")||type("video/webm"))&&bytes.size()>=5&&bytes.starts_with("\x1a\x45\xdf\xa3"))return Format::webm;
        if(type("video/x-flv")&&bytes.size()>=13&&bytes.starts_with("FLV")&&bytes[3]==1){
            const auto flags=static_cast<unsigned char>(bytes[4]);
            if(!(flags&4)||(flags&~5u))return {};
            std::uint32_t offset=0;
            for(unsigned i=5;i<9;++i)offset=(offset<<8)|static_cast<unsigned char>(bytes[i]);
            std::array<char,4> tag{};
            if(offset>=9&&offset<=total-4&&read_at(fd,offset,tag)&&tag==std::array<char,4>{})return Format::flv;
        }
        return {};
    }
    static bool jpeg(std::string_view mime,std::string_view bytes)noexcept{
        return mime.substr(0,mime.find(';'))=="image/jpeg"&&bytes.size()>=5&&
            bytes.starts_with("\xff\xd8\xff")&&bytes.ends_with("\xff\xd9");
    }
    static NativeResolveError error(E e)noexcept{
        switch(e){
        case E::none:return NativeResolveError::none;
        case E::cancelled:return NativeResolveError::cancelled;
        case E::timeout:return NativeResolveError::provider_timeout;
        case E::network:return NativeResolveError::network_error;
        case E::denied:case E::redirect:case E::too_large:return NativeResolveError::rejected;
        default:return NativeResolveError::provider_error;
        }
    }
    [[nodiscard]] NativeWebResponse fetch_asset(const NativeResolveContext& c,std::u16string_view requested,
        Asset kind,std::size_t cap,Clock::time_point deadline,const Fetch& fetch,const NativeWebWrapper::BodySink* sink=nullptr)const{
        if(c.stop.stop_requested())return {E::cancelled};
        if(Clock::now()>=deadline)return {E::timeout};
        if(!c.admit||requested.size()>8192)return {E::denied};
        std::atomic_bool cancelled{false};
        const std::stop_callback callback(c.stop,[&]{cancelled.store(true,std::memory_order_relaxed);});
        constexpr std::size_t max_redirects=2;
        std::array<ResourceText,max_redirects+1> seen{};seen[0]=requested;
        for(std::size_t hop=0;hop<=max_redirects;++hop){
            if(cancelled.load(std::memory_order_relaxed))return {E::cancelled};
            auto url=native_utf16_to_utf8(seen[hop]);if(!url)return {hop?E::redirect:E::denied};
            auto host=authority(*url);if(!host||!asset_path(*url,*host,kind))return {hop?E::redirect:E::denied};
            const auto pin=pins_.find(*host);
            if(pin==pins_.end()||!c.admit(seen[hop]))return {hop?E::redirect:E::denied};
            const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
            if(remaining<=0)return {E::timeout};
            NativeWebRequest req{};req.url=std::move(*url);req.max_body=cap;
            req.max_redirects=0;req.capture_redirect=true;req.timeout_ms=static_cast<long>(remaining);
            // A redirect must acquire a new exact pin for the same asset
            // class. No URL, credentials or automatic redirect authority is
            // handed to libcurl or the decoder for an unadmitted next hop.
            const NativeWebWrapper::Resolve resolve=[&pin](std::string_view name,unsigned port,std::string_view scheme)
                ->std::optional<std::string>{
                if(name!=pin->first||port!=443||scheme!="https")return {};
                return pin->second;
            };
            NativeWebResponse response;
            if(fetch)response=fetch(req,resolve,&cancelled);
            else if(sink)response=NativeWebWrapper::send_stream(req,resolve,&cancelled,*sink,upstream_proxy_port_);
            else if(upstream_proxy_port_)response=NativeWebWrapper::send_via_loopback_connect(req,resolve,&cancelled,upstream_proxy_port_);
            else response=NativeWebWrapper::send(req,resolve,&cancelled);
            if(c.stop.stop_requested())return {E::cancelled};
            if(Clock::now()>=deadline)return {E::timeout};
            if(response.error==E::redirect){
                if(hop==max_redirects||!response.redirect_location||response.redirect_location->size()>8192)return {E::redirect};
                auto next=native_utf8_to_utf16(*response.redirect_location);
                if(!next||next->empty()||std::ranges::find(seen,*next)!=seen.end())return {E::redirect};
                seen[hop+1]=std::move(*next);continue;
            }
            if(response.error!=E::none)return {response.error};
            if(response.status!=200)return {E::status};
            if(response.body.size()>cap)return {E::too_large};
            if(sink&&fetch){
                if(!(*sink)({response.body.data(),response.body.size()}))return {c.stop.stop_requested()?E::cancelled:Clock::now()>=deadline?E::timeout:E::network};
                std::string{}.swap(response.body);
            }
            response.redirect_location.reset();return response;
        }
        return {E::redirect};
    }
public:
    // Administrator-controlled immutable exact public IPv4 pins. No wildcard
    // pin, DNS lookup, user-selected IP, alternate port or origin fallback.
    [[nodiscard]] static std::shared_ptr<const NativeYoutubeHttp> admit(std::span<const Pin> pins,std::uint16_t proxy_port=0){
        if(pins.empty()||pins.size()>max_pins)return {};
        std::map<std::string,std::string,std::less<>> admitted;
        for(const auto& pin:pins){
            if((pin.host!="i.ytimg.com"&&!media_host(pin.host))||
                !Media::admitted_https_path("https://"+pin.host+"/probe",pin.host,pin.ipv4)||
                !admitted.emplace(pin.host,pin.ipv4).second)return {};
        }
        return std::shared_ptr<const NativeYoutubeHttp>(new NativeYoutubeHttp(std::move(admitted),proxy_port));
    }

    // Pure URI and exact endpoint admission for the resolver owner. The
    // actual fetch independently repeats these checks and applies the pin.
    [[nodiscard]] bool admitted_uri(std::u16string_view requested)const{
        if(requested.size()>8192)return false;
        auto url=native_utf16_to_utf8(requested);if(!url)return false;
        auto host=authority(*url);
        return host&&pins_.contains(*host)&&(asset_path(*url,*host,Asset::audio)||asset_path(*url,*host,Asset::thumbnail)||
            asset_path(*url,*host,Asset::manifest)||asset_path(*url,*host,Asset::segment));
    }
    [[nodiscard]] bool admitted_audio_uri(std::u16string_view requested)const{
        if(requested.size()>8192)return false;
        auto url=native_utf16_to_utf8(requested);if(!url)return false;
        auto host=authority(*url);
        return host&&pins_.contains(*host)&&(asset_path(*url,*host,Asset::audio)||asset_path(*url,*host,Asset::manifest));
    }

    [[nodiscard]] Media::Prepared prepare_audio(const NativeResolveContext& c,std::u16string_view uri,
        const Fetch& fetch={})const{
        auto limit=std::min(c.deadline,Clock::now()+Media::max_wait);
        if(c.stop.stop_requested())return {audio::FfmpegDescriptor{},Format::m4a,E::cancelled};
        if(Clock::now()>=limit)return {audio::FfmpegDescriptor{},Format::m4a,E::timeout};
        if(uri.size()>8192)return {audio::FfmpegDescriptor{},Format::m4a,E::denied};
        auto url=native_utf16_to_utf8(uri);
        auto host=url?authority(*url):std::optional<std::string_view>{};
        if(host&&asset_path(*url,*host,Asset::manifest)){
            using Hls=audio::NativeHlsMedia;
            const auto origin="https://"+std::string(*host);
            const auto admit_segment=[&](std::string_view line)->std::optional<std::string>{
                std::string segment=line.starts_with('/')&&!line.starts_with("//")?origin+std::string(line):std::string(line);
                auto name=authority(segment);
                if(!name||!asset_path(segment,*name,Asset::segment)||!pins_.contains(*name))return {};
                auto wide=native_utf8_to_utf16(segment);
                if(!wide||!c.admit||!c.admit(*wide))return {};
                return segment;
            };
            const auto get=[&](const std::string& target,std::size_t cap)->NativeWebResponse{
                auto wide=native_utf8_to_utf16(target);if(!wide)return {E::denied};
                return fetch_asset(c,*wide,target==*url?Asset::manifest:Asset::segment,cap,limit,fetch);
            };
            auto prepared=Hls::prepare_finite(*url,c.stop,limit,get,[&](std::string_view body){
                return Hls::parse_finite(body,admit_segment,128,8192,6,true);
            },max_audio,2*1024*1024);
            return {std::move(prepared.input),Format::mpegts,prepared.error};
        }
        if(!host||!asset_path(*url,*host,Asset::audio)||!pins_.contains(*host))return {audio::FfmpegDescriptor{},Format::m4a,E::denied};
        audio::FfmpegDescriptor scratch(static_cast<int>(syscall(SYS_memfd_create,"mssv-youtube-audio",MFD_CLOEXEC|MFD_ALLOW_SEALING)));
        if(!scratch)return {audio::FfmpegDescriptor{},Format::m4a,E::network};
        std::size_t total=0;
        const NativeWebWrapper::BodySink sink=[&](std::span<const char> bytes){
            if(bytes.size()>max_audio-total)return false;
            for(std::size_t offset=0;offset<bytes.size();){
                if(c.stop.stop_requested()||Clock::now()>=limit)return false;
                const auto n=write(scratch.get(),bytes.data()+offset,bytes.size()-offset);
                if(n<0&&errno==EINTR)continue;
                if(n<=0)return false;
                offset+=static_cast<std::size_t>(n);
            }
            total+=bytes.size();return true;
        };
        auto response=fetch_asset(c,uri,Asset::audio,max_audio,limit,fetch,&sink);
        if(response.error!=E::none)return {audio::FfmpegDescriptor{},Format::m4a,response.error};
        auto format=audio_format(response.content_type,scratch.get(),total);
        if(!format)return {audio::FfmpegDescriptor{},Format::m4a,E::invalid};
        return Media::seal_descriptor(std::move(scratch),*format,c.stop,limit);
    }

    // Shared resolver-worker continuation for an actual resolved resource.
    // No repeat extractor call and no URL leaves the worker's ownership.
    [[nodiscard]] NativeResolveResult<audio::PreparedMediaFile> prepare_resolved(const NativeResolveContext& c,
        const NativePlayResource& play,const Fetch& fetch={})const{
        using Result=NativeResolveResult<audio::PreparedMediaFile>;
        if(play.resource.audio_type!=u"youtube"||!provider_detail::video_id(play.resource.resource_id)||
            play.temporary_file||play.temporary_file_path||play.icy_stream)return Result::failure(NativeResolveError::rejected);
        auto media=prepare_audio(c,play.play_uri,fetch);
        if(!media.ok())return Result::failure(error(media.error));
        return Result::success({std::move(media.input),media.format,0});
    }

    // Execute on the owner's existing media startup worker. Resolve a fresh
    // canonical ID, then consume transient signed candidates inside this call.
    // The returned data can enter start_file_media using only fd and format.
    // This finite audio lane accepts only a metadata-only provider.
    [[nodiscard]] ResolvedAudio resolve_audio(const NativeYtdlMetadataBackend& backend,const NativeResolveContext& c,
        const NativeAudioResource& resource,const Fetch& fetch={})const{
        using R=NativeResolveError;
        ResolvedAudio out;
        if(resource.audio_type!=u"youtube"||!provider_detail::video_id(resource.resource_id)){
            out.error=R::invalid;return out;
        }
        // One metadata call per job. All alternatives stay inside worker
        // ownership; the descriptor and canonical metadata alone can return.
        auto data=backend.backend().metadata(c,resource.resource_id);
        if(!data.ok()){out.error=data.error;return out;}
        if(c.cancelled()){out.error=R::cancelled;return out;}
        if(!data.value->formats||data.value->formats->empty()){out.error=R::no_playable_format;return out;}
        if(!c.admit){out.error=R::rejected;return out;}
        const auto limit=std::min(c.deadline,Clock::now()+Media::max_wait);
        NativeResolveContext transfer{c.stop,limit,c.admit};
        constexpr std::size_t max_attempts=3;
        std::array<std::u16string_view,max_attempts> attempted{};
        const auto admitted=[&](const NativeYtdlFormat& format){
            return !transfer.cancelled()&&admitted_audio_uri(*format.url)&&transfer.admit(*format.url)&&
                std::ranges::find(attempted,std::u16string_view(*format.url))==attempted.end();
        };
        out.error=R::rejected;
        for(std::size_t attempt=0;attempt<max_attempts;++attempt){
            if(transfer.cancelled()){out.error=c.stop.stop_requested()?R::cancelled:R::provider_timeout;return out;}
            const NativeYtdlFormat* selected=nullptr;
            // Reserve the final credit for a pinned finite HLS alternative
            // if both of the previous admitted transfer attempts failed.
            if(attempt+1==max_attempts)selected=native_filter_best_enhanced(*data.value->formats,[&](const auto& format){
                return native_is_hls_manifest(*format.url)&&admitted(format);
            });
            if(!selected)selected=native_filter_best_enhanced(*data.value->formats,admitted);
            if(!selected)return out;
            attempted[attempt]=*selected->url;
            out.media=prepare_audio(transfer,*selected->url,fetch);
            out.error=error(out.media.error);
            if(out.media.ok()){
                out.resource=resource;
                out.resource.title=data.value->auto_title().value_or(u"Youtube-"+resource.resource_id);
                out.song_info=native_ytdl_song_info(*data.value);
                return out;
            }
            if(out.media.error!=E::status&&out.media.error!=E::invalid&&out.media.error!=E::network&&out.media.error!=E::too_large)return out;
        }
        return out;
    }

    [[nodiscard]] NativeResolveError thumbnail(const NativeResolveContext& c,std::u16string_view uri,
        const NativeResolver::ThumbnailConsumer& consumer,const Fetch& fetch={})const{
        if(!consumer)return NativeResolveError::invalid;
        const auto limit=std::min(c.deadline,Clock::now()+Media::max_wait);
        auto response=fetch_asset(c,uri,Asset::thumbnail,max_thumbnail,limit,fetch);
        if(response.error!=E::none)return error(response.error);
        if(!jpeg(response.content_type,response.body))return NativeResolveError::provider_error;
        if(c.stop.stop_requested()||Clock::now()>=limit)return NativeResolveError::cancelled;
        const auto accepted=consumer(std::as_bytes(std::span(response.body.data(),response.body.size())));
        if(c.stop.stop_requested()||Clock::now()>=limit)return NativeResolveError::cancelled;
        return accepted?NativeResolveError::none:NativeResolveError::provider_error;
    }

    [[nodiscard]] static auto thumbnail_callback(std::shared_ptr<const NativeYoutubeHttp> owner)
        ->decltype(NativeYoutubeBackend::thumbnail){
        if(!owner)return {};
        return [owner=std::move(owner)](const auto& context,auto uri,const auto& consumer){
            return owner->thumbnail(context,uri,consumer);
        };
    }

    // Directly compatible with NativeBotLifecycle::PrepareTypedFile. The
    // lifecycle invokes it on its existing startup worker and derives the
    // decoder argv from the admitted descriptor's actual container format.
    using PlaybackPrepare=std::function<audio::PreparedMediaFile(std::stop_token,Clock::time_point)>;
    [[nodiscard]] static PlaybackPrepare playback_prepare(std::shared_ptr<const NativeYoutubeHttp> owner,
        const NativeYtdlMetadataBackend& backend,NativeAudioResource resource,
        std::function<bool(std::u16string_view)> admit,Fetch fetch={}){
        if(!owner||!admit||resource.audio_type!=u"youtube"||!provider_detail::video_id(resource.resource_id))return {};
        return [owner=std::move(owner),backend,resource=std::move(resource),admit=std::move(admit),fetch=std::move(fetch)]
            (std::stop_token stop,Clock::time_point deadline){
            NativeResolveContext context{stop,deadline,admit};
            auto resolved=owner->resolve_audio(backend,context,resource,fetch);
            if(resolved.ok())return audio::PreparedMediaFile{std::move(resolved.media.input),resolved.media.format};
            int code=EIO;
            switch(resolved.error){
            case NativeResolveError::cancelled:code=ECANCELED;break;
            case NativeResolveError::provider_timeout:code=ETIMEDOUT;break;
            case NativeResolveError::invalid:case NativeResolveError::rejected:
            case NativeResolveError::authentication_required:code=EACCES;break;
            case NativeResolveError::not_found:case NativeResolveError::no_playable_format:code=ENOENT;break;
            default:break;
            }
            return audio::PreparedMediaFile{audio::FfmpegDescriptor{},resolved.media.format,code};
        };
    }
};
}
