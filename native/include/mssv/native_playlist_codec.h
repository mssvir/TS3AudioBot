// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_json.h"
#include "mssv/native_resource_playlist.h"
#include "mssv/playlist_shuffle.h"
#include <functional>
namespace mssv {
namespace native_playlist_codec_detail {
inline std::optional<ResourceText> text(const NativeJson* n){
    if(!n)return {};
    auto s=std::get_if<std::string>(&n->value);if(!s)return {};
    return native_utf8_to_utf16(*s);
}
inline std::optional<NativeJson> json_text(std::u16string_view s){
    auto v=native_utf16_to_utf8(s);if(!v)return {};return NativeJson{std::move(*v)};
}
inline std::optional<ResourceText> percent_decode(std::string_view s){
    std::string bytes;
    for(std::size_t i=0;i<s.size();++i){
        if(s[i]=='%'){
            if(s.size()-i<3)return {};
            auto hi=native_json_detail::hex(s[i+1]),lo=native_json_detail::hex(s[i+2]);
            if(hi<0||lo<0)return {};
            bytes.push_back(static_cast<char>((hi<<4)|lo));
            i+=2;
        }else bytes.push_back(s[i]);
    }
    return native_utf8_to_utf16(bytes);
}
}
inline std::optional<NativeJson> native_audio_resource_json(const NativeAudioResource& r){
    using namespace native_playlist_codec_detail;
    auto id=json_text(r.resource_id),type=json_text(r.audio_type);
    if(!id||!type||r.resource_id.empty()||r.audio_type.empty())return {};
    NativeJson::Object o{{"type",std::move(*type)},{"resid",std::move(*id)}};
    if(r.title){auto title=json_text(*r.title);if(!title)return {};o.emplace("title",std::move(*title));}
    else o.emplace("title",NativeJson{});
    if(r.additional){
        NativeJson::Object a;
        for(auto& [key,v]:*r.additional){auto k=native_utf16_to_utf8(key);auto value=json_text(v);if(!k||!value)return {};a.emplace(std::move(*k),std::move(*value));}
        o.emplace("add",NativeJson{std::move(a)});
    }
    return NativeJson{std::move(o)};
}
inline std::optional<NativeAudioResource> native_audio_resource_from_json(const NativeJson& n){
    using namespace native_playlist_codec_detail;
    auto id=text(n.member("resid")),type=text(n.member("type"));
    if(!id||id->empty()||!type||type->empty())return {};
    NativeAudioResource r{std::move(*id),{},std::move(*type),{}};
    if(auto title=n.member("title");title&&!std::holds_alternative<std::nullptr_t>(title->value)){
        r.title=text(title);if(!r.title)return {};
    }
    if(auto add=n.member("add");add&&!std::holds_alternative<std::nullptr_t>(add->value)){
        auto o=std::get_if<NativeJson::Object>(&add->value);if(!o||o->size()>256)return {};
        r.additional.emplace();
        for(auto& [k,v]:*o){auto key=native_utf8_to_utf16(k),val=text(&v);if(!key||!val)return {};
            r.additional->emplace(std::move(*key),std::move(*val));}
    }
    return r;
}
struct NativePlaylistFile { NativePlaylist playlist;int version=-1;std::size_t skipped=0; };
class NativePlaylistCodec {
public:
    static constexpr int version=3;
    static constexpr std::size_t max_file=8*1024*1024,max_line=1024*1024;
    [[nodiscard]] static std::optional<NativePlaylistFile> decode(std::string_view bytes){
        using namespace native_playlist_codec_detail;
        if(bytes.size()>max_file)return {};
        if(bytes.starts_with("\xef\xbb\xbf"))bytes.remove_prefix(3);
        NativePlaylistFile result;
        bool header=true,seen_meta=false,seen_version=false;
        while(!bytes.empty()){
            auto end=bytes.find('\n');auto line=bytes.substr(0,end);
            if(end==bytes.npos)bytes={};else bytes.remove_prefix(end+1);
            if(line.ends_with('\r'))line.remove_suffix(1);
            if(line.size()>max_line)return {};
            if(line.empty()){header=false;continue;}
            auto sep=line.find(':');if(sep==line.npos){++result.skipped;continue;}
            auto key=line.substr(0,sep),val=line.substr(sep+1);
            if(header&&key=="version"){
                if(seen_version)return {};
                seen_version=true;
                auto r=std::from_chars(val.data(),val.data()+val.size(),result.version);
                if(r.ec!=std::errc{}||r.ptr!=val.data()+val.size()||result.version<0||result.version>version)return {};
                continue;
            }
            if(header&&key=="meta"){
                if(seen_meta)return {};
                seen_meta=true;
                auto n=NativeJsonParser::parse(val);if(!n)return {};
                auto title=text(n->member("title"));if(!title)return {};
                result.playlist.set_title(*title);header=false;continue;
            }
            if(header){++result.skipped;continue;}
            std::optional<NativeAudioResource> resource;
            if(key=="rsj"){
                auto n=NativeJsonParser::parse(val);if(!n)return {};
                resource=native_audio_resource_from_json(*n);
                if(!resource)return {};
            }else if(key=="rs"){
                auto colon=val.find(':');if(colon==val.npos)return {};
                val.remove_prefix(colon+1);
                auto a=val.find(',');if(a==val.npos)return {};
                auto b=val.find(',',a+1);if(b==val.npos)return {};
                auto type=native_utf8_to_utf16(val.substr(0,a));
                auto id=percent_decode(val.substr(a+1,b-a-1)),title=percent_decode(val.substr(b+1));
                if(!type||type->empty()||!id||id->empty()||!title)return {};
                resource=NativeAudioResource{std::move(*id),std::move(*title),std::move(*type),{}};
            }else{++result.skipped;continue;}
            if(result.playlist.add({std::move(*resource),{}})!=PlaylistEdit::ok)return {};
        }
        return result;
    }
    [[nodiscard]] static std::optional<std::string> encode(const NativePlaylist& list){
        auto title=native_playlist_codec_detail::json_text(list.title());if(!title)return {};
        NativeJson meta{NativeJson::Object{{"count",NativeJson{static_cast<std::uint64_t>(list.size())}},{"title",std::move(*title)}}};
        auto head=NativeJsonWriter::serialize(meta);if(!head)return {};
        std::string result="version:3\nmeta:"+*head+"\n\n";
        for(auto& item:list.items()){
            auto n=native_audio_resource_json(item.resource);if(!n)return {};
            auto row=NativeJsonWriter::serialize(*n);if(!row||row->size()>max_line-4||row->size()+5>max_file-result.size())return {};
            result+="rsj:"+*row+"\n";
        }
        return result;
    }
};
// Storage adapters own directory descriptors, lock/atomic replace and
// persistence. Queue mutations are serialised by the owning bot.
class NativePlaylistManager {
    NativePlaylist mix_;
    PlaylistShuffle shuffle_;
    std::int32_t index_=0,seed_=0;
    bool random_=false;
    PlaylistLoop loop_=PlaylistLoop::off;
    std::function<std::int32_t()> next_seed_;
    bool sync(){
        auto size=static_cast<std::int32_t>(mix_.size());
        if(!size)return false;
        if(random_){if(!shuffle_.set_length(size))return false;
            if(shuffle_.index()<0||shuffle_.index()>=size)return shuffle_.set_index(0);}
        else if(index_<0||index_>=size)index_=0;
        return true;
    }
public:
    explicit NativePlaylistManager(std::function<std::int32_t()> next_seed={}):next_seed_(std::move(next_seed)){mix_.set_title(u"Now Playing");}
    [[nodiscard]] const NativePlaylist& current_list()const noexcept{return mix_;}
    [[nodiscard]] std::int32_t index()const noexcept{return random_?shuffle_.index():index_;}
    [[nodiscard]] PlaylistLoop loop()const noexcept{return loop_;}
    [[nodiscard]] bool random()const noexcept{return random_;}
    [[nodiscard]] std::int32_t seed()const noexcept{return seed_;}
    void set_loop(PlaylistLoop mode)noexcept{loop_=mode;}
    void set_seed(std::int32_t seed)noexcept{seed_=seed;shuffle_.set_seed(seed);}
    [[nodiscard]] bool set_index(std::int32_t i){
        if(i<0||static_cast<std::size_t>(i)>=mix_.size()||!sync())return false;
        if(random_)return shuffle_.set_index(i);
        index_=i;return true;
    }
    [[nodiscard]] bool set_random(bool value){
        if(value==random_)return true;
        auto old=index();random_=value;
        if(mix_.size()==0)return true;
        return sync()&&set_index(old);
    }
    [[nodiscard]] PlaylistEdit queue(NativePlaylistItem item){return mix_.add(std::move(item));}
    [[nodiscard]] PlaylistEdit queue(std::span<const NativePlaylistItem> items){return mix_.add_range(items);}
    void clear()noexcept{mix_.clear();index_=0;(void)shuffle_.set_length(0);}
    [[nodiscard]] std::optional<NativePlaylistItem> move(PlaylistMove direction,bool manual=true){
        if(!sync())return {};
        if(direction==PlaylistMove::current||(loop_==PlaylistLoop::one&&!manual))return mix_.at(static_cast<std::size_t>(index()));
        bool forward=direction==PlaylistMove::next,ended=false;
        if(random_){
            auto e=shuffle_.step(forward);if(!e)return {};ended=*e;
            if(ended&&next_seed_)set_seed(next_seed_());
        }else{
            auto length=static_cast<std::int32_t>(mix_.size());
            index_=forward?(index_+1)%length:(index_+length-1)%length;
            ended=forward?index_==0:index_==length-1;
        }
        if(ended&&loop_==PlaylistLoop::off&&!manual)return {};
        return mix_.at(static_cast<std::size_t>(index()));
    }
};
} // namespace mssv
