// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include <span>
namespace mssv {
struct NativeJspfMeta{std::string key,value;};
struct NativeJspfEntry{
    std::optional<std::string> title;
    std::optional<std::int64_t> duration_ms;
    std::optional<std::vector<NativeJspfMeta>> meta;
    std::optional<std::vector<std::string>> locations;
};
struct NativeJspfPlaylist {
    std::optional<std::string> title,creator,path,filename;
    std::optional<std::vector<NativeJspfEntry>> tracks;
    std::vector<std::string> track_paths()const{
        std::vector<std::string> out;
        if(tracks)for(auto& t:*tracks)if(t.locations&&!t.locations->empty())out.push_back(t.locations->front());
        return out;
    }
};
namespace jspf_detail {
inline bool text(const NativeJson* j,std::optional<std::string>& out){
    if(!j||std::holds_alternative<std::nullptr_t>(j->value))return true;
    auto p=std::get_if<std::string>(&j->value);if(!p)return false;out=*p;return true;
}
inline NativeJson text_json(const std::optional<std::string>& t){return t?NativeJson{*t}:NativeJson{};}
}
inline std::optional<NativeJspfPlaylist> native_jspf_parse(std::string_view input){
    auto j=NativeJsonParser::parse(input);if(!j||!std::holds_alternative<NativeJson::Object>(j->value))return {};
    NativeJspfPlaylist out;
    if(!jspf_detail::text(j->member("title"),out.title)||!jspf_detail::text(j->member("creator"),out.creator)||
        !jspf_detail::text(j->member("Path"),out.path)||!jspf_detail::text(j->member("FileName"),out.filename))return {};
    auto tracks=j->member("track");
    if(!tracks||std::holds_alternative<std::nullptr_t>(tracks->value))return out;
    auto rows=std::get_if<NativeJson::Array>(&tracks->value);if(!rows||rows->size()>4096)return {};
    out.tracks.emplace();
    for(auto& row:*rows){
        if(!std::holds_alternative<NativeJson::Object>(row.value))return {};
        NativeJspfEntry e;
        if(!jspf_detail::text(row.member("title"),e.title))return {};
        if(auto d=row.member("duration");d&&!std::holds_alternative<std::nullptr_t>(d->value)){
            if(auto n=std::get_if<std::int64_t>(&d->value))e.duration_ms=*n;
            else if(auto n=std::get_if<std::uint64_t>(&d->value);n&&*n<=static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                e.duration_ms=static_cast<std::int64_t>(*n);
            else return {};
        }
        if(auto l=row.member("location");l&&!std::holds_alternative<std::nullptr_t>(l->value)){
            auto a=std::get_if<NativeJson::Array>(&l->value);if(!a||a->size()>256)return {};
            e.locations.emplace();
            for(auto& v:*a){auto p=std::get_if<std::string>(&v.value);if(!p)return {};e.locations->push_back(*p);}
        }
        if(auto m=row.member("meta");m&&!std::holds_alternative<std::nullptr_t>(m->value)){
            auto a=std::get_if<NativeJson::Array>(&m->value);if(!a||a->size()>256)return {};
            e.meta.emplace();
            for(auto& v:*a){
                auto o=std::get_if<NativeJson::Object>(&v.value);if(!o||o->size()!=1)return {};
                auto& [key,value]=*o->begin();auto p=std::get_if<std::string>(&value.value);
                if(key.empty()||!p||p->empty())return {};e.meta->push_back({key,*p});
            }
        }
        out.tracks->push_back(std::move(e));
    }
    return out;
}
inline std::optional<std::string> native_jspf_write(const NativeJspfPlaylist& p){
    using O=NativeJson::Object;using A=NativeJson::Array;
    using jspf_detail::text_json;
    O root{{"title",text_json(p.title)},{"creator",text_json(p.creator)},
        {"Path",text_json(p.path)},{"FileName",text_json(p.filename)},{"track",NativeJson{}}};
    if(p.tracks){
        if(p.tracks->size()>4096)return {};
        A tracks;
        for(auto& t:*p.tracks){
            O row{{"title",text_json(t.title)},{"duration",t.duration_ms?NativeJson{*t.duration_ms}:NativeJson{}},
                {"meta",NativeJson{}},{"location",NativeJson{}}};
            if(t.locations){
                if(t.locations->size()>256)return {};
                A a;for(auto& s:*t.locations)a.push_back(NativeJson{s});row["location"]=NativeJson{std::move(a)};
            }
            if(t.meta){
                if(t.meta->size()>256)return {};
                A a;for(auto& m:*t.meta){if(m.key.empty()||m.value.empty())return {};a.push_back(NativeJson{O{{m.key,NativeJson{m.value}}}});}
                row["meta"]=NativeJson{std::move(a)};
            }
            tracks.push_back(NativeJson{std::move(row)});
        }
        root["track"]=NativeJson{std::move(tracks)};
    }
    return NativeJsonWriter::serialize(NativeJson{std::move(root)});
}
}
