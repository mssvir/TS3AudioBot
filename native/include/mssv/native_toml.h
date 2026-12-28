// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_config_tree.h"
#include "mssv/native_json.h"
#include <set>
#include <limits>
namespace mssv {
// Bounded TOML subset for legacy bot and rights files. Unsupported syntax
// is rejected, never silently skipped. Full TOML date/time, multiline
// string, alternate-base numeric and comment round-trip support is pending.
class NativeTomlParser {
    using N=NativeConfigNode;using T=N::Table;using A=N::Array;
    std::string_view s_;std::size_t p_=0,nodes_=0;
    T root_;T* current_=&root_;
    static constexpr std::size_t max_nodes=65536,max_depth=32,max_size=8*1024*1024;
    [[nodiscard]] bool eof()const noexcept{return p_==s_.size();}
    [[nodiscard]] char peek()const noexcept{return eof()?'\0':s_[p_];}
    bool take(char c)noexcept{if(peek()!=c||eof())return false;++p_;return true;}
    void horizontal(){while(peek()==' '||peek()=='\t')++p_;}
    void comment(){if(take('#'))while(!eof()&&peek()!='\n'&&peek()!='\r')++p_;}
    bool newline(){if(take('\n'))return true;if(take('\r'))return take('\n');return false;}
    void space(){for(;;){horizontal();comment();if(!newline())break;}}
    static bool bare(char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-';}
    std::optional<std::string> quoted(){
        char q=peek();if(q!='"'&&q!='\'')return {};++p_;
        std::string out;
        while(!eof()){
            auto start=p_;char c=s_[p_++];
            if(c==q)return out;
            if(c=='\r'||c=='\n'||(static_cast<unsigned char>(c)<32&&c!='\t'))return {};
            if(c=='\\'&&q=='"'){
                if(eof())return {};
                switch(s_[p_++]){
                    case 'b':out+='\b';break;case 't':out+='\t';break;case 'n':out+='\n';break;
                    case 'f':out+='\f';break;case 'r':out+='\r';break;case '"':out+='"';break;case '\\':out+='\\';break;
                    case 'u':case 'U':{
                        auto count=s_[p_-1]=='u'?4u:8u;std::uint32_t cp=0;
                        if(s_.size()-p_<count)return {};
                        for(unsigned i=0;i<count;++i){auto n=native_json_detail::hex(s_[p_++]);if(n<0)return {};cp=(cp<<4)|static_cast<unsigned>(n);}
                        if(cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||cp==0)return {};
                        native_json_detail::utf8_append(out,cp);break;
                    }
                    default:return {};
                }
            }else{
                p_=start;std::uint32_t cp;if(!native_json_detail::utf8_unit(s_,p_,cp)||cp==0)return {};
                out.append(s_.substr(start,p_-start));
            }
            if(out.size()>65536)return {};
        }return {};
    }
    std::optional<std::vector<std::string>> key(){
        std::vector<std::string> parts;
        for(;;){
            horizontal();std::optional<std::string> k;
            if(peek()=='"'||peek()=='\'')k=quoted();
            else{auto b=p_;while(bare(peek()))++p_;if(b==p_)return {};k=std::string(s_.substr(b,p_-b));}
            if(!k||k->empty()||k->size()>256||parts.size()>=max_depth)return {};
            parts.push_back(std::move(*k));horizontal();if(!take('.'))return parts;
        }
    }
    T* descend(T& table,const std::vector<std::string>& parts,std::size_t count,bool latest_array){
        T* t=&table;
        for(std::size_t i=0;i<count;++i){
            auto it=t->find(parts[i]);
            if(it==t->end()){
                if(++nodes_>max_nodes)return nullptr;
                it=t->emplace(parts[i],N{T{}}).first;
            }
            auto n=&it->second;
            if(auto obj=n->table())t=obj;
            else if(latest_array){
                auto a=std::get_if<A>(&n->value);
                if(!a||a->empty()||!a->back().table())return nullptr;
                t=a->back().table();
            }else return nullptr;
        }return t;
    }
    bool assign(T& t,std::vector<std::string> path,N value){
        auto parent=descend(t,path,path.size()-1,false);
        return parent&&parent->emplace(std::move(path.back()),std::move(value)).second;
    }
    std::optional<N> number(){
        auto start=p_;
        while(!eof()&&peek()!=' '&&peek()!='\t'&&peek()!='\n'&&peek()!='\r'&&peek()!=','&&peek()!=']'&&peek()!='}'&&peek()!='#')++p_;
        auto raw=s_.substr(start,p_-start);if(raw.empty()||raw.size()>128)return {};
        if(raw=="true")return N{true};
        if(raw=="false")return N{false};
        std::string token;
        auto digit=[](char c){return c>='0'&&c<='9';};
        for(std::size_t i=0;i<raw.size();++i){
            if(raw[i]=='_'){if(i==0||i+1==raw.size()||!digit(raw[i-1])||!digit(raw[i+1]))return {};}
            else token+=raw[i];
        }
        auto t=std::string_view(token);if(t.starts_with('+'))t.remove_prefix(1);
        auto digits=t;if(digits.starts_with('-'))digits.remove_prefix(1);
        if(digits.empty()||!digit(digits.front())||(digits.size()>1&&digits.front()=='0'&&digit(digits[1])))return {};
        if(t.find_first_of(".eE")!=t.npos){
            double x;auto r=std::from_chars(t.data(),t.data()+t.size(),x);
            if(r.ec!=std::errc{}||r.ptr!=t.data()+t.size()||!std::isfinite(x))return {};
            return N{x};
        }
        std::int64_t x;auto r=std::from_chars(t.data(),t.data()+t.size(),x);
        if(r.ec!=std::errc{}||r.ptr!=t.data()+t.size())return {};
        return N{x};
    }
    std::optional<N> value(std::size_t depth){
        horizontal();if(depth>max_depth||++nodes_>max_nodes||eof())return {};
        if(peek()=='"'||peek()=='\''){auto q=quoted();if(!q)return {};return N{std::move(*q)};}
        if(take('[')){
            A a;space();if(take(']'))return N{std::move(a)};
            for(;;){
                auto v=value(depth+1);if(!v||a.size()>=4096)return {};a.push_back(std::move(*v));
                space();if(take(']'))return N{std::move(a)};
                if(!take(','))return {};
                space();
                if(take(']'))return N{std::move(a)};
            }
        }
        if(take('{')){
            T t;horizontal();if(take('}'))return N{std::move(t)};
            for(;;){
                auto k=key();if(!k||!take('='))return {};
                auto v=value(depth+1);if(!v||!assign(t,std::move(*k),std::move(*v)))return {};
                horizontal();if(take('}'))return N{std::move(t)};if(!take(','))return {};
            }
        }
        return number();
    }
    bool header(){
        bool array=take('[');
        auto path=key();if(!path||!take(']')||(array&&!take(']')))return false;
        auto parent=descend(root_,*path,path->size()-1,true);if(!parent)return false;
        auto& last=path->back();
        if(array){
            auto it=parent->find(last);
            if(it==parent->end())it=parent->emplace(last,N{A{}}).first;
            auto a=std::get_if<A>(&it->second.value);
            if(!a||a->size()>=4096||++nodes_>max_nodes)return false;
            // Do not keep pointers to array element tables across reallocation.
            a->push_back(N{T{}});current_=a->back().table();
        }else{
            // Existing explicit or implicit table re-opening is accepted in
            // this subset; duplicate assigned keys are always rejected.
            auto it=parent->find(last);
            if(it==parent->end()){if(++nodes_>max_nodes)return false;it=parent->emplace(last,N{T{}}).first;}
            current_=it->second.table();if(!current_)return false;
        }
        return true;
    }
    explicit NativeTomlParser(std::string_view s):s_(s){}
public:
    [[nodiscard]] static std::optional<N> parse(std::string_view source){
        if(source.size()>max_size||source.find('\0')!=source.npos)return {};
        if(source.starts_with("\xef\xbb\xbf"))source.remove_prefix(3);
        NativeTomlParser p(source);
        for(;;){
            p.space();if(p.eof())return N{std::move(p.root_)};
            if(p.take('[')){if(!p.header())return {};}
            else{
                auto k=p.key();if(!k||!p.take('='))return {};
                auto v=p.value(0);if(!v||!p.assign(*p.current_,std::move(*k),std::move(*v)))return {};
            }
            p.horizontal();p.comment();if(!p.eof()&&!p.newline())return {};
        }
    }
};
[[nodiscard]] inline std::optional<NativeConfigNode> native_config_from_json(const NativeJson& j,std::size_t depth=0){
    using N=NativeConfigNode;if(depth>32)return {};
    if(auto p=std::get_if<bool>(&j.value))return N{*p};
    if(auto p=std::get_if<std::int64_t>(&j.value))return N{*p};
    if(auto p=std::get_if<double>(&j.value))return N{*p};
    if(auto p=std::get_if<std::string>(&j.value))return N{*p};
    if(auto p=std::get_if<NativeJson::Array>(&j.value)){
        N::Array a;for(auto& x:*p){auto n=native_config_from_json(x,depth+1);if(!n)return {};a.push_back(std::move(*n));}return N{std::move(a)};
    }
    if(auto p=std::get_if<NativeJson::Object>(&j.value)){
        N::Table t;for(auto& [k,x]:*p){auto n=native_config_from_json(x,depth+1);if(!n)return {};t.emplace(k,std::move(*n));}return N{std::move(t)};
    }
    return {};
}
[[nodiscard]] inline std::optional<NativeConfigState::Values> native_flatten_config(
    const NativeConfigNode& root,const NativeConfigSchema& schema){
    NativeConfigState::Values result;
    auto visit=[&](auto&& self,const NativeConfigNode& n,std::string path,std::size_t depth)->bool{
        if(depth>32||result.size()>4096)return false;
        if(!path.empty()&&schema.field(path))return result.emplace(std::move(path),n).second;
        auto t=n.table();if(!t)return false;
        for(auto& [k,x]:*t){
            if(k.empty()||k.find('.')!=k.npos)return false;
            if(!self(self,x,path.empty()?k:path+"."+k,depth+1))return false;
        }return true;
    };
    if(!visit(visit,root,"",0))return {};
    return result;
}
} // namespace mssv
