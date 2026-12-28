// Licensed under OSL-3.0. Worker-only typed yt-dlp metadata adapter.
// No shell, download, cookies, implicit executable discovery or network
// authority. The injected capture owner must enforce external egress and
// executable/environment custody, not merely validate the target string.
#pragma once
#include "mssv/native_youtube_provider.h"
#include "mssv/native_json.h"

namespace mssv {
enum class NativeYtdlStatus {ok,denied,cancelled,timeout,unavailable,overflow,failed,cleanup_failed,
    not_found,authentication_required,no_playable_format,network_error,provider_timeout};
struct NativeYtdlCapture {
    NativeYtdlStatus status=NativeYtdlStatus::failed;
    std::string json{};
};
inline constexpr std::size_t native_ytdl_output_limit=2*1024*1024;
using NativeYtdlCaptureRunner=std::function<NativeYtdlCapture(const NativeYtdlInvocation&,
    std::stop_token,std::chrono::steady_clock::time_point)>;

namespace ytdl_backend_detail {
inline bool search_query(std::u16string_view query)noexcept{
    return !query.empty()&&query.size()<=256&&std::ranges::all_of(query,[](char16_t ch){return ch>=32&&ch!=127;});
}
inline std::optional<NativeYtdlInvocation> metadata_invocation(std::string_view executable,
    NativeYtdlOperation op,std::string_view target){
    if(op==NativeYtdlOperation::download)return {};
    auto invocation=native_ytdl_invocation({std::string(executable),{},{},{}},op,target);
    if(!invocation)return {};
    auto& args=invocation->arguments;
    // Explicitly disable the default JS runtime and remote component loading.
    // A compatible pinned extractor/runtime profile is a separate gate.
    args.insert(args.end()-2,{"--simulate","--no-cache-dir","--no-plugin-dirs","--no-progress",
        "--no-update","--no-js-runtimes","--no-remote-components","--no-cookies","--no-cookies-from-browser",
        "--socket-timeout","10","--retries","0","--extractor-retries","0"});
    if(op==NativeYtdlOperation::playlist)args.insert(args.end()-2,{"--playlist-end","1000"});
    return invocation;
}

// Reconstruct the complete invocation at the executable boundary. The last
// argument is typed and canonical, never an arbitrary URL or option string.
inline bool valid_metadata_invocation(const NativeYtdlInvocation& invocation){
    if(invocation.arguments.empty()||invocation.arguments.back().size()>16384)return false;
    const std::string_view target=invocation.arguments.back();
    auto utf=native_utf8_to_utf16(target);if(!utf)return false;
    constexpr std::string_view watch="https://www.youtube.com/watch?v=";
    constexpr std::string_view playlist="https://www.youtube.com/playlist?list=";
    constexpr std::string_view search="ytsearch10:";
    std::optional<NativeYtdlInvocation> expected;
    if(target.starts_with(watch)&&provider_detail::video_id(std::u16string_view(*utf).substr(watch.size())))
        expected=metadata_invocation(invocation.executable,NativeYtdlOperation::single,target);
    else if(target.starts_with(playlist)&&provider_detail::slug(std::u16string_view(*utf).substr(playlist.size()),256))
        expected=metadata_invocation(invocation.executable,NativeYtdlOperation::playlist,target);
    else if(target.starts_with(search)&&search_query(std::u16string_view(*utf).substr(search.size())))
        expected=metadata_invocation(invocation.executable,NativeYtdlOperation::search,target.substr(search.size()));
    return expected&&expected->arguments==invocation.arguments;
}

inline NativeResolveError error(NativeYtdlStatus status)noexcept{
    switch(status){
    case NativeYtdlStatus::denied:case NativeYtdlStatus::overflow:return NativeResolveError::rejected;
    case NativeYtdlStatus::cancelled:case NativeYtdlStatus::timeout:return NativeResolveError::cancelled;
    case NativeYtdlStatus::unavailable:return NativeResolveError::unavailable;
    case NativeYtdlStatus::cleanup_failed:return NativeResolveError::cleanup_failed;
    case NativeYtdlStatus::not_found:return NativeResolveError::not_found;
    case NativeYtdlStatus::authentication_required:return NativeResolveError::authentication_required;
    case NativeYtdlStatus::no_playable_format:return NativeResolveError::no_playable_format;
    case NativeYtdlStatus::network_error:return NativeResolveError::network_error;
    case NativeYtdlStatus::provider_timeout:return NativeResolveError::provider_timeout;
    default:return NativeResolveError::provider_error;
    }
}
inline bool object(const NativeJson& n)noexcept{return std::holds_alternative<NativeJson::Object>(n.value);}
inline bool absent(const NativeJson* n)noexcept{return !n||std::holds_alternative<std::nullptr_t>(n->value);}
inline bool text(const NativeJson& n,std::string_view key,std::optional<ResourceText>& out,std::size_t cap=4096){
    auto p=n.member(key);out.reset();if(absent(p))return true;
    auto s=std::get_if<std::string>(&p->value);
    if(!s||s->size()>cap||s->find('\0')!=s->npos)return false;
    auto value=native_utf8_to_utf16(*s);
    if(!value)return false;
    out=std::move(*value);return true;
}
inline std::optional<double> numeric(const NativeJson& n)noexcept{
    if(auto p=std::get_if<double>(&n.value))return *p;
    if(auto p=std::get_if<std::int64_t>(&n.value))return static_cast<double>(*p);
    if(auto p=std::get_if<std::uint64_t>(&n.value))return static_cast<double>(*p);
    return {};
}
template<class T>
inline bool number(const NativeJson& n,std::string_view key,std::optional<T>& out,double max){
    auto p=n.member(key);out.reset();if(absent(p))return true;
    auto v=numeric(*p);
    if(!v||!std::isfinite(*v)||*v<0||*v>max)return false;
    if constexpr(std::is_integral_v<T>){if(std::floor(*v)!=*v)return false;}
    out=static_cast<T>(*v);return true;
}
inline bool https_candidate(std::u16string_view url)noexcept{
    if(url.size()>8192||!url.starts_with(u"https://"))return false;
    // Signed query strings are retained but never logged or treated as
    // approved endpoints. A later owner must admit actual destinations.
    auto authority=url.substr(8);authority=authority.substr(0,authority.find_first_of(u"/?#"));
    return !authority.empty()&&authority.find_first_of(u"@:%[]")==authority.npos&&
        url.find(u'#')==url.npos&&std::ranges::all_of(url,[](char16_t c){return c>0x20&&c<0x7f&&c!=u'\\';});
}
inline bool format(const NativeJson& n,NativeYtdlFormat& f){
    return object(n)&&text(n,"vcodec",f.vcodec,128)&&text(n,"acodec",f.acodec,128)&&
        text(n,"format",f.format,1024)&&text(n,"format_id",f.format_id,128)&&
        text(n,"url",f.url,8192)&&text(n,"ext",f.ext,32)&&number(n,"abr",f.abr,1000000)&&
        number(n,"asr",f.asr,1000000)&&number(n,"tbr",f.tbr,1000000)&&
        number(n,"width",f.width,32768)&&number(n,"height",f.height,32768);
}
inline std::optional<NativeJson> parse(std::string_view bytes){
    return NativeJsonParser::parse(bytes,{native_ytdl_output_limit,32768,32,65536});
}
inline std::optional<NativeYtdlDump> single(std::string_view bytes,std::u16string_view expected){
    auto root=parse(bytes);NativeYtdlDump out;
    if(!root||!object(*root)||!text(*root,"id",out.id,64)||out.id!=expected||
        !text(*root,"extractor",out.extractor,64)||out.extractor!=u"youtube"||
        !text(*root,"extractor_key",out.extractor_key,64)||!text(*root,"title",out.title)||
        !text(*root,"track",out.track)||!text(*root,"artist",out.artist))return {};
    std::optional<float> duration;
    if(!number(*root,"duration",duration,86400000))return {};
    out.duration=duration.value_or(0);
    const auto* node=root->member("formats");
    const auto* rows=node?std::get_if<NativeJson::Array>(&node->value):nullptr;
    if(!rows||rows->size()>512)return {};
    out.formats.emplace();
    for(const auto& row:*rows){
        NativeYtdlFormat f;
        if(!format(row,f))return {};
        // This initial adapter selects only explicit audio-only formats.
        // Combined/video-only, missing codec, and non-HTTPS are excluded.
        if(f.vcodec==u"none"&&f.acodec&&!f.acodec->empty()&&*f.acodec!=u"none"&&
            f.url&&https_candidate(*f.url)&&native_usable_format(f))out.formats->push_back(std::move(f));
    }
    return out;
}
inline std::optional<NativeYtdlPlaylistDump> list(std::string_view bytes,std::size_t cap,
    NativeYtdlOperation operation,std::optional<std::u16string_view> expected){
    auto root=parse(bytes);NativeYtdlPlaylistDump out;
    std::optional<ResourceText> kind;
    if(!root||!object(*root)||!text(*root,"id",out.id,4096)||!text(*root,"title",out.title)||
        !text(*root,"extractor",out.extractor,128)||!text(*root,"extractor_key",out.extractor_key,128)||
        !text(*root,"_type",kind,32)||kind!=u"playlist")return {};
    if(operation==NativeYtdlOperation::playlist){
        const bool tab=out.extractor==u"youtube:tab"&&(!out.extractor_key||out.extractor_key==u"YoutubeTab");
        const bool playlist=out.extractor==u"youtube:playlist"&&(!out.extractor_key||out.extractor_key==u"YoutubePlaylist");
        if(!expected||out.id!=*expected||(!tab&&!playlist))return {};
    }else if(operation!=NativeYtdlOperation::search||out.extractor!=u"youtube:search"||
        (out.extractor_key&&out.extractor_key!=u"YoutubeSearch"))return {};
    const auto* n=root->member("entries");const auto* rows=n?std::get_if<NativeJson::Array>(&n->value):nullptr;
    if(!rows||rows->size()>cap)return {};
    out.entries.emplace();
    for(const auto& row:*rows){
        if(std::holds_alternative<std::nullptr_t>(row.value))continue;
        NativeYtdlPlaylistEntry entry;
        std::optional<ResourceText> key;
        if(!object(row)||!text(row,"id",entry.id,64)||!text(row,"title",entry.title)||
            !text(row,"ie_key",key,64))return {};
        if(entry.id&&provider_detail::video_id(*entry.id)&&(!key||*key==u"Youtube"))
            out.entries->push_back(std::move(entry));
    }
    return out;
}
}

class NativeYtdlMetadataBackend final {
public:
    using Error=NativeResolveError;
    using Thumbnail=decltype(NativeYoutubeBackend::thumbnail);
    using FormatAdmit=std::function<bool(std::u16string_view)>;
    explicit NativeYtdlMetadataBackend(std::string executable,NativeYtdlCaptureRunner runner,Thumbnail thumbnail={},FormatAdmit format_admit={})
        :executable_(std::move(executable)),runner_(std::move(runner)),thumbnail_(std::move(thumbnail)),format_admit_(std::move(format_admit)){}
    [[nodiscard]] NativeYoutubeBackend backend()const{
        auto self=*this;
        NativeYoutubeBackend out{};
        out.metadata=[self](const NativeResolveContext& c,std::u16string_view id){
            using R=NativeResolveResult<NativeYtdlDump>;
            if(!provider_detail::video_id(id))return R::failure(Error::invalid);
            auto url=u"https://www.youtube.com/watch?v="+ResourceText(id);
            if(c.cancelled())return R::failure(Error::cancelled);
            if(!c.admit||!c.admit(url))return R::failure(Error::rejected);
            auto r=self.invoke(c,NativeYtdlOperation::single,url);
            if(r.status!=NativeYtdlStatus::ok)return R::failure(ytdl_backend_detail::error(r.status));
            auto decoded=ytdl_backend_detail::single(r.json,id);
            if(c.cancelled())return R::failure(Error::cancelled);
            if(!decoded)return R::failure(Error::provider_error);
            if(!decoded->formats||decoded->formats->empty())return R::failure(Error::no_playable_format);
            if(self.format_admit_){
                std::erase_if(*decoded->formats,[&](const auto& format){return !format.url||!self.format_admit_(*format.url);});
                if(c.cancelled())return R::failure(Error::cancelled);
                if(decoded->formats->empty())return R::failure(Error::rejected);
            }
            return R::success(std::move(*decoded));
        };
        out.playlist=[self](const NativeResolveContext& c,std::u16string_view uri){
            using R=NativeResolveResult<NativeYtdlPlaylistDump>;
            auto id=provider_detail::yt_list(uri);if(!id)return R::failure(Error::invalid);
            auto url=u"https://www.youtube.com/playlist?list="+*id;
            if(c.cancelled())return R::failure(Error::cancelled);
            if(!c.admit||!c.admit(url))return R::failure(Error::rejected);
            return self.invoke_list(c,NativeYtdlOperation::playlist,url,1000,*id);
        };
        out.search=[self](const NativeResolveContext& c,std::u16string_view query){
            using R=NativeResolveResult<NativeYtdlPlaylistDump>;
            if(!ytdl_backend_detail::search_query(query))
                return R::failure(Error::invalid);
            if(c.cancelled())return R::failure(Error::cancelled);
            if(!c.admit||!c.admit(u"https://www.youtube.com/"))return R::failure(Error::rejected);
            return self.invoke_list(c,NativeYtdlOperation::search,query,10);
        };
        // Only a trusted owner may supply the thumbnail fetch. The download
        // path remains unset until playback owns admitted descriptors.
        out.thumbnail=thumbnail_;
        return out;
    }
    [[nodiscard]] bool register_with(NativeResourceResolver& resolver)const{
        if(executable_.empty()||executable_.front()!='/'||!runner_)return false;
        return resolver.add(NativeYoutubeProvider(backend()).resolver());
    }
private:
    NativeYtdlCapture invoke(const NativeResolveContext& c,NativeYtdlOperation op,std::u16string_view target)const{
        using S=NativeYtdlStatus;
        if(c.cancelled())return {S::cancelled};
        if(!runner_)return {S::unavailable};
        auto utf8=native_utf16_to_utf8(target);if(!utf8)return {S::denied};
        auto invocation=ytdl_backend_detail::metadata_invocation(executable_,op,*utf8);
        if(!invocation)return {S::denied};
        if(!ytdl_backend_detail::valid_metadata_invocation(*invocation))return {S::denied};
        NativeYtdlCapture result;
        try{result=runner_(*invocation,c.stop,c.deadline);}
        catch(...){return {S::failed};}
        if(result.status==S::cleanup_failed)return {S::cleanup_failed};
        if(c.cancelled())return {S::cancelled};
        if(result.status!=S::ok)return {result.status};
        if(result.json.size()>native_ytdl_output_limit)return {S::overflow};
        return result;
    }
    NativeResolveResult<NativeYtdlPlaylistDump> invoke_list(const NativeResolveContext& c,
        NativeYtdlOperation op,std::u16string_view target,std::size_t cap,std::optional<std::u16string_view> expected={})const{
        using R=NativeResolveResult<NativeYtdlPlaylistDump>;
        auto r=invoke(c,op,target);
        if(r.status!=NativeYtdlStatus::ok)return R::failure(ytdl_backend_detail::error(r.status));
        auto decoded=ytdl_backend_detail::list(r.json,cap,op,expected);
        if(c.cancelled())return R::failure(Error::cancelled);
        return decoded?R::success(std::move(*decoded)):R::failure(Error::provider_error);
    }
    const std::string executable_;
    const NativeYtdlCaptureRunner runner_;
    const Thumbnail thumbnail_;
    const FormatAdmit format_admit_;
};
}
