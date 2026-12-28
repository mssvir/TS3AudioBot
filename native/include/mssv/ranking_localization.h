// KBTS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ranking_interfaces.h"
#include "mssv/native_json.h"
namespace mssv::ranking {
class RankingLocalization:public ILocalizationManager{
    using Dictionary=std::map<std::string,std::string,std::less<>>;
    using Languages=std::map<std::string,Dictionary,std::less<>>;
    Languages translations_;
    bool marker_;
    static std::string lower(std::string_view text){
        std::string s(text);for(char& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return s;
    }
    static bool code(std::string_view text)noexcept{
        if(text.empty()||text.size()>16)return false;
        for(char c:text)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_'))return false;return true;
    }
    static std::optional<Dictionary> decode(const NativeJson& json){
        auto obj=std::get_if<NativeJson::Object>(&json.value);if(!obj||obj->size()>4096)return {};
        Dictionary out;for(auto& [key,v]:*obj){
            auto s=std::get_if<std::string>(&v.value);if(!s||key.empty()||key.size()>256||s->size()>65536)return {};out.emplace(key,*s);
        }return out;
    }
public:
    explicit RankingLocalization(bool marker=false):marker_(marker){}
    bool load_translations(std::string_view raw)override{
        auto json=NativeJsonParser::parse(raw);if(!json)return false;
        auto obj=std::get_if<NativeJson::Object>(&json->value);if(!obj||obj->size()>128)return false;
        Languages staged;for(auto& [key,v]:*obj){
            if(!code(key))return false;auto pack=decode(v);if(!pack||!staged.emplace(lower(key),std::move(*pack)).second)return false;
        }translations_.swap(staged);return true;
    }
    bool load_directory(int directory){
        using namespace native_config_io_detail;
        auto files=entries(directory);if(!files)return false;
        Languages staged;std::size_t total=0;
        for(auto& file:*files){
            if(!std::string_view(file).ends_with(".json"))continue;
            auto lang=std::string_view(file).substr(0,file.size()-5);
            if(!code(lang)||staged.size()>=128)return false;
            std::string raw;if(read_file(directory,file.c_str(),raw)!=NativeConfigIo::ok||raw.size()>8*1024*1024-total)return false;
            total+=raw.size();auto json=NativeJsonParser::parse(raw);if(!json)return false;
            auto pack=decode(*json);if(!pack||!staged.emplace(lower(lang),std::move(*pack)).second)return false;
        }translations_.swap(staged);return true;
    }
    std::string get_translation(std::string_view country,std::string_view key)const override{
        static const std::map<std::string_view,std::string_view> language{
            {"ua","ru"},{"by","ru"},{"lt","ru"},{"ru","ru"},{"de","de"},{"at","de"},{"ch","de"},{"us","en"},{"ca","en"},
            {"ae","ae"},{"cz","cz"},{"ir","ir"},{"pl","pl"},{"tr","tr"},{"hu","hu"},{"fi","fi"}};
        auto c=lower(country);auto i=language.find(c);std::string_view lang=i==language.end()?"en":i->second;
        auto lookup=[&](std::string_view code)->const std::string*{
            auto p=translations_.find(code);if(p==translations_.end())return nullptr;
            auto v=p->second.find(key);return v==p->second.end()?nullptr:&v->second;
        };
        if(auto s=lookup(lang))return *s;if(auto s=lookup("en"))return *s;
        return marker_?"[Missing translation: "+std::string(key)+"]":std::string(key);
    }
};
class LegacyRankingLocalization:public RankingLocalization{
public:LegacyRankingLocalization():RankingLocalization(true){}
};
}
