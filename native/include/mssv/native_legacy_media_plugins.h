// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Legacy media plugin adapters reuse the native resolver and admitted catalog;
// no independent process, credentials, playback queue or filesystem walker.
#pragma once
#include "mssv/native_youtube_provider.h"
#include "mssv/native_json.h"
#include <set>
namespace mssv {
inline std::optional<ResourceText> legacy_youtube_id(std::u16string_view link) {
    if(link.size()>4096)return {};
    ResourceText lowered(link);
    for(auto& c:lowered)if(c>=u'A'&&c<=u'Z')c=static_cast<char16_t>(c+32);
    if(lowered.starts_with(u"[url]")&&lowered.ends_with(u"[/url]"))
        link=link.substr(5,link.size()-11);
    if(!link.starts_with(u"https://")&&!link.starts_with(u"http://"))return {};
    return provider_detail::yt_id(link);
}
inline NativeResolveResult<NativePlayResource> legacy_byt_resolve(
    const NativeYoutubeProvider& provider,const NativeResolveContext& context,
    std::u16string_view input,bool search) {
    using R=NativeResolveResult<NativePlayResource>;
    if(context.cancelled())return R::failure(NativeResolveError::cancelled);
    if(!context.admit||input.empty()||input.size()>4096||
       !native_utf16_to_utf8(input)||input.find(u'\0')!=input.npos)
        return R::failure(NativeResolveError::invalid);
    auto resolver=provider.resolver();
    // Caller supplies the existing direct-download provider and its bounded
    // worker. The same admission policy applies to the actual output file.
    if(search) {
        auto results=resolver.search(context,input);
        if(!results.ok())return R::failure(results.error);
        if(results.value->empty())return R::failure(NativeResolveError::not_found);
        if(context.cancelled())return R::failure(NativeResolveError::cancelled);
        return provider.by_id(context,results.value->front());
    }
    auto id=legacy_youtube_id(input);
    if(!id)return R::failure(NativeResolveError::invalid);
    auto canonical=u"https://youtu.be/"+*id;
    if(!context.admit(canonical))return R::failure(NativeResolveError::rejected);
    return provider.by_id(context,{*id,{},u"youtube",{}});
}
inline std::optional<std::string> legacy_youtube_duration(std::string_view input) {
    // ISO 8601 nonnegative day/time duration used by YouTube. Fractions and
    // calendar units are deliberately rejected rather than approximated.
    if(input.size()<3||input.size()>64||input.front()!='P')return {};
    input.remove_prefix(1);
    bool time=false,any=false,time_value=false;
    unsigned order=0;
    std::uint64_t total=0;
    while(!input.empty()) {
        if(input.front()=='T') {
            if(time)return {};
            time=true;input.remove_prefix(1);continue;
        }
        auto end=input.find_first_not_of("0123456789");
        if(end==0||end==input.npos)return {};
        std::uint64_t n=0;
        auto r=std::from_chars(input.data(),input.data()+end,n);
        if(r.ec!=std::errc{})return {};
        const char unit=input[end];
        unsigned next=0;
        std::uint64_t factor=0;
        if(!time&&unit=='D'){next=1;factor=86400;}
        if(time&&unit=='H'){next=2;factor=3600;}
        if(time&&unit=='M'){next=3;factor=60;}
        if(time&&unit=='S'){next=4;factor=1;}
        if(!factor||next<=order||n>(315576000000ULL-total)/factor)return {};
        order=next;total+=n*factor;any=true;
        if(time)time_value=true;
        input.remove_prefix(end+1);
    }
    if(!any||(time&&!time_value))return {};
    auto pair=[](std::uint64_t n){return (n<10?"0":"")+std::to_string(n);};
    return pair(total/3600%24)+";"+pair(total/60%60)+";"+pair(total%60);
}
inline std::optional<std::string> legacy_media_text(std::string_view value,std::size_t limit=1024) {
    if(value.empty()||value.size()>limit||!native_utf8_to_utf16(value))return {};
    std::string out;
    for(unsigned char c:value) {
        if(c=='[')out+="［";
        else if(c==']')out+="］";
        else if(c<32||c==127)out+=' ';
        else out+=static_cast<char>(c);
        if(out.size()>limit)return {};
    }
    return out;
}
inline std::optional<std::string> legacy_youtube_title(unsigned status,std::string_view body,
    std::u16string_view expected_id) {
    if(status<200||status>=300||body.size()>1024*1024||!provider_detail::video_id(expected_id))return {};
    auto root=NativeJsonParser::parse(body);
    if(!root)return {};
    auto items=root->member("items");
    auto array=items?std::get_if<NativeJson::Array>(&items->value):nullptr;
    if(!array||array->size()!=1)return {};
    const auto& item=array->front();
    auto id=native_utf16_to_utf8(expected_id);
    auto id_node=item.member("id"),snippet=item.member("snippet"),details=item.member("contentDetails");
    auto actual=id_node?std::get_if<std::string>(&id_node->value):nullptr;
    if(!id||!actual||*actual!=*id||!snippet||!details)return {};
    auto title_node=snippet->member("title"),duration_node=details->member("duration");
    auto title=title_node?std::get_if<std::string>(&title_node->value):nullptr;
    auto duration=duration_node?std::get_if<std::string>(&duration_node->value):nullptr;
    if(!title||!duration)return {};
    auto safe=legacy_media_text(*title),formatted=legacy_youtube_duration(*duration);
    if(!safe||!formatted)return {};
    return "[b][color=black]YOU[/color][color=red]TUBE[/color][/b] - "+*safe+
        " | Duration: "+*formatted+" - [url=https://youtu.be/"+*id+"](LINK)[/url]";
}
class LegacyYoutubeCounter {
    std::optional<std::int64_t> day_;
    std::uint64_t count_=0;
public:
    bool record(std::int64_t day) {
        if(day<0||(day_&&day<*day_))return false;
        if(day_!=day){day_=day;count_=0;}
        if(count_==std::numeric_limits<std::uint64_t>::max())return false;
        ++count_;return true;
    }
    std::uint64_t count()const noexcept{return count_;}
};
inline bool legacy_mp3_name(std::string_view name) {
    if(name.size()<=4||name.size()>255||name.find_first_of("/\\\r\n")!=name.npos||
       name.find('\0')!=name.npos||!native_utf8_to_utf16(name))return false;
    auto suffix=name.substr(name.size()-4);
    return suffix[0]=='.'&&(suffix[1]=='m'||suffix[1]=='M')&&
        (suffix[2]=='p'||suffix[2]=='P')&&suffix[3]=='3';
}
// Only names returned by a confined, owner-admitted media catalog are
// accepted. The catalog owner reopens the selected entry securely for play.
class LegacyMp3Catalog {
    std::vector<std::string> files_;
public:
    bool replace(std::span<const std::string> names) {
        if(names.size()>8192)return false;
        std::set<std::string,std::less<>> seen;
        std::vector<std::string> next;
        for(const auto& name:names) {
            if(!legacy_mp3_name(name)||!seen.insert(name).second)return false;
            next.push_back(name);
        }
        std::sort(next.begin(),next.end());
        files_.swap(next);return true;
    }
    std::optional<std::string> find(std::string_view literal)const {
        if(literal.empty()||literal.size()>255||literal.find_first_of("/\\*?\r\n")!=literal.npos||
           literal.find('\0')!=literal.npos||!native_utf8_to_utf16(literal))return {};
        for(const auto& name:files_)if(name.find(literal)!=name.npos)return name;
        return {};
    }
    std::optional<std::string> random_at(std::size_t unbiased_index)const {
        if(unbiased_index>=files_.size())return {};
        return files_[unbiased_index];
    }
    std::size_t size()const noexcept{return files_.size();}
    std::optional<std::string> page(std::size_t start,std::size_t limit=30)const {
        if(start>files_.size()||!limit||limit>100)return {};
        if(files_.empty())return "No files found.";
        std::string result="\nFiles Found:\n";
        for(std::size_t i=start;i<files_.size()&&i-start<limit;++i) {
            auto safe=legacy_media_text(files_[i]);
            if(!safe||result.size()+safe->size()>7500)return {};
            result+=*safe+"\n";
        }
        return result+"\nPlay with !datei filename";
    }
};
inline std::optional<std::string> legacy_now_playing(std::string_view source,
    std::string_view title,std::uint64_t requests) {
    if(source.empty()||source.size()>16384)return {};
    auto base=source.substr(source.find_last_of("/\\")==source.npos?0:source.find_last_of("/\\")+1);
    if(legacy_mp3_name(base)) {
        auto safe=legacy_media_text(base);
        if(!safe)return {};
        return "Now playing: "+*safe;
    }
    auto safe=legacy_media_text(title);
    if(!safe)return {};
    return "Now playing: "+*safe+" | Today: "+std::to_string(requests)+" requests";
}
} // namespace mssv
