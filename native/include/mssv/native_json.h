// Licensed under the Open Software License v. 3.0.
#pragma once
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <utility>
namespace mssv {
struct NativeJson {
    using Array=std::vector<NativeJson>;
    using Object=std::map<std::string,NativeJson,std::less<>>;
    using Value=std::variant<std::nullptr_t,bool,std::int64_t,std::uint64_t,double,std::string,Array,Object>;
    Value value=nullptr;
    [[nodiscard]] const NativeJson* member(std::string_view key)const noexcept{
        auto p=std::get_if<Object>(&value);if(!p)return nullptr;
        auto it=p->find(key);return it==p->end()?nullptr:&it->second;
    }
};
namespace native_json_detail {
inline bool utf8_unit(std::string_view s,std::size_t& pos,std::uint32_t& cp)noexcept{
    if(pos>=s.size())return false;
    auto first=static_cast<unsigned char>(s[pos++]);
    if(first<0x80){cp=first;return true;}
    unsigned count=0;std::uint32_t minimum=0;
    if(first>=0xc2&&first<=0xdf){count=1;cp=first&0x1f;minimum=0x80;}
    else if(first>=0xe0&&first<=0xef){count=2;cp=first&0xf;minimum=0x800;}
    else if(first>=0xf0&&first<=0xf4){count=3;cp=first&7;minimum=0x10000;}
    else return false;
    if(count>s.size()-pos)return false;
    while(count--){auto b=static_cast<unsigned char>(s[pos++]);if((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&0x3f);}
    return cp>=minimum&&cp<=0x10ffff&&!(cp>=0xd800&&cp<=0xdfff);
}
inline void utf8_append(std::string& out,std::uint32_t cp){
    if(cp<0x80)out.push_back(static_cast<char>(cp));
    else if(cp<0x800){out.push_back(static_cast<char>(0xc0|(cp>>6)));out.push_back(static_cast<char>(0x80|(cp&63)));}
    else if(cp<0x10000){out.push_back(static_cast<char>(0xe0|(cp>>12)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
    else{out.push_back(static_cast<char>(0xf0|(cp>>18)));out.push_back(static_cast<char>(0x80|((cp>>12)&63)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
}
inline int hex(char c)noexcept{
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
}
[[nodiscard]] inline std::optional<std::string> native_utf16_to_utf8(std::u16string_view s){
    std::string out;
    for(std::size_t i=0;i<s.size();++i){
        std::uint32_t cp=s[i];
        if(cp>=0xd800&&cp<=0xdbff){
            if(++i==s.size()||s[i]<0xdc00||s[i]>0xdfff)return {};
            cp=0x10000+((cp-0xd800)<<10)+(s[i]-0xdc00);
        }else if(cp>=0xdc00&&cp<=0xdfff)return {};
        native_json_detail::utf8_append(out,cp);
    }
    return out;
}
[[nodiscard]] inline std::optional<std::u16string> native_utf8_to_utf16(std::string_view s){
    std::u16string out;
    for(std::size_t pos=0;pos<s.size();){
        std::uint32_t cp;
        if(!native_json_detail::utf8_unit(s,pos,cp))return {};
        if(cp<0x10000)out.push_back(static_cast<char16_t>(cp));
        else{cp-=0x10000;out.push_back(static_cast<char16_t>(0xd800|(cp>>10)));out.push_back(static_cast<char16_t>(0xdc00|(cp&1023)));}
    }
    return out;
}
struct NativeJsonLimits {std::size_t bytes=8*1024*1024,nodes=65536,depth=64,string_bytes=1024*1024;};
class NativeJsonParser {
    std::string_view s_;NativeJsonLimits lim_;std::size_t p_=0,nodes_=0;
    void whitespace()noexcept{while(p_<s_.size()&&(s_[p_]==' '||s_[p_]=='\t'||s_[p_]=='\n'||s_[p_]=='\r'))++p_;}
    bool take(char c)noexcept{if(p_<s_.size()&&s_[p_]==c){++p_;return true;}return false;}
    bool literal(std::string_view l)noexcept{if(!s_.substr(p_).starts_with(l))return false;p_+=l.size();return true;}
    static bool digit(char c)noexcept{return c>='0'&&c<='9';}
    std::optional<std::uint32_t> hex4()noexcept{
        if(s_.size()-p_<4)return {};
        std::uint32_t v=0;
        for(int i=0;i<4;++i){auto n=native_json_detail::hex(s_[p_++]);if(n<0)return {};v=(v<<4)|static_cast<unsigned>(n);}
        return v;
    }
    std::optional<std::string> string(){
        if(!take('"'))return {};
        std::string out;
        while(p_<s_.size()){
            if(take('"'))return out;
            if(take('\\')){
                if(p_==s_.size())return {};
                switch(s_[p_++]){
                    case '"':out.push_back('"');break;case '\\':out.push_back('\\');break;case '/':out.push_back('/');break;
                    case 'b':out.push_back('\b');break;case 'f':out.push_back('\f');break;case 'n':out.push_back('\n');break;
                    case 'r':out.push_back('\r');break;case 't':out.push_back('\t');break;
                    case 'u':{
                        auto cp=hex4();if(!cp)return {};
                        if(*cp>=0xd800&&*cp<=0xdbff){
                            if(!literal("\\u"))return {};
                            auto low=hex4();
                            if(!low||*low<0xdc00||*low>0xdfff)return {};
                            *cp=0x10000+((*cp-0xd800)<<10)+(*low-0xdc00);
                        }else if(*cp>=0xdc00&&*cp<=0xdfff)return {};
                        native_json_detail::utf8_append(out,*cp);break;
                    }
                    default:return {};
                }
            }else{
                auto start=p_;std::uint32_t cp;
                if(!native_json_detail::utf8_unit(s_,p_,cp)||cp<32)return {};
                out.append(s_.substr(start,p_-start));
            }
            if(out.size()>lim_.string_bytes)return {};
        }
        return {};
    }
    std::optional<NativeJson> number(){
        auto start=p_;bool neg=take('-'),real=false;
        if(p_==s_.size())return {};
        if(take('0')){if(p_<s_.size()&&digit(s_[p_]))return {};}
        else{if(!digit(s_[p_]))return {};while(p_<s_.size()&&digit(s_[p_]))++p_;}
        if(take('.')){real=true;auto pos=p_;while(p_<s_.size()&&digit(s_[p_]))++p_;if(pos==p_)return {};}
        if(p_<s_.size()&&(s_[p_]=='e'||s_[p_]=='E')){
            real=true;++p_;if(!take('+'))take('-');auto pos=p_;
            while(p_<s_.size()&&digit(s_[p_]))++p_;
            if(pos==p_)return {};
        }
        const char* b=s_.data()+start;const char* e=s_.data()+p_;
        if(!real){
            std::int64_t x;auto r=std::from_chars(b,e,x);if(r.ec==std::errc{}&&r.ptr==e)return NativeJson{x};
            if(neg)return {};
            std::uint64_t u;auto q=std::from_chars(b,e,u);if(q.ec==std::errc{}&&q.ptr==e)return NativeJson{u};return {};
        }
        double x;auto r=std::from_chars(b,e,x,std::chars_format::general);
        if(r.ec!=std::errc{}||r.ptr!=e||!std::isfinite(x))return {};
        return NativeJson{x};
    }
    std::optional<NativeJson> value(std::size_t depth){
        whitespace();if(depth>lim_.depth||++nodes_>lim_.nodes||p_==s_.size())return {};
        if(s_[p_]=='"'){auto v=string();if(!v)return {};return NativeJson{std::move(*v)};}
        if(take('{')){
            NativeJson::Object o;whitespace();if(take('}'))return NativeJson{std::move(o)};
            for(;;){whitespace();auto k=string();whitespace();if(!k||!take(':'))return {};
                auto v=value(depth+1);if(!v||!o.emplace(std::move(*k),std::move(*v)).second)return {};
                whitespace();if(take('}'))return NativeJson{std::move(o)};if(!take(','))return {};}
        }
        if(take('[')){
            NativeJson::Array a;whitespace();if(take(']'))return NativeJson{std::move(a)};
            for(;;){auto v=value(depth+1);if(!v)return {};a.push_back(std::move(*v));
                whitespace();if(take(']'))return NativeJson{std::move(a)};if(!take(','))return {};}
        }
        if(literal("true"))return NativeJson{true};
        if(literal("false"))return NativeJson{false};
        if(literal("null"))return NativeJson{nullptr};
        return number();
    }
    NativeJsonParser(std::string_view s,NativeJsonLimits limits):s_(s),lim_(limits){}
public:
    [[nodiscard]] static std::optional<NativeJson> parse(std::string_view s,NativeJsonLimits limits={}){
        if(s.size()>limits.bytes||limits.depth>128)return {};
        NativeJsonParser p(s,limits);auto result=p.value(0);p.whitespace();
        if(p.p_!=s.size())return {};
        return result;
    }
};
class NativeJsonWriter {
    std::string out_;NativeJsonLimits lim_;std::size_t nodes_=0;
    bool append(std::string_view s){if(s.size()>lim_.bytes-out_.size())return false;out_.append(s);return true;}
    bool quote(std::string_view s){
        if(s.size()>lim_.string_bytes||!append("\""))return false;
        for(std::size_t p=0;p<s.size();){
            auto start=p;std::uint32_t cp;if(!native_json_detail::utf8_unit(s,p,cp))return false;
            if(cp=='"'||cp=='\\'){char escaped[2]={'\\',static_cast<char>(cp)};if(!append({escaped,2}))return false;}
            else if(cp<32){constexpr char hex[]="0123456789abcdef";char escaped[6]={'\\','u','0','0',hex[cp>>4],hex[cp&15]};if(!append({escaped,6}))return false;}
            else if(!append(s.substr(start,p-start)))return false;
        }
        return append("\"");
    }
    template<class T>bool numeric(T value){
        char b[128];auto r=std::to_chars(b,b+sizeof b,value);
        return r.ec==std::errc{}&&append({b,static_cast<std::size_t>(r.ptr-b)});
    }
    bool write(const NativeJson& n,std::size_t depth){
        if(depth>lim_.depth||++nodes_>lim_.nodes)return false;
        if(std::holds_alternative<std::nullptr_t>(n.value))return append("null");
        if(auto p=std::get_if<bool>(&n.value))return append(*p?"true":"false");
        if(auto p=std::get_if<std::int64_t>(&n.value))return numeric(*p);
        if(auto p=std::get_if<std::uint64_t>(&n.value))return numeric(*p);
        if(auto p=std::get_if<double>(&n.value))return std::isfinite(*p)&&numeric(*p);
        if(auto p=std::get_if<std::string>(&n.value))return quote(*p);
        if(auto p=std::get_if<NativeJson::Array>(&n.value)){
            if(!append("["))return false;
            bool first=true;
            for(auto& child:*p){if(!first&&!append(","))return false;first=false;if(!write(child,depth+1))return false;}return append("]");
        }
        auto& o=std::get<NativeJson::Object>(n.value);
        if(!append("{"))return false;
        bool first=true;
        for(auto& [key,child]:o){if(!first&&!append(","))return false;first=false;if(!quote(key)||!append(":")||!write(child,depth+1))return false;}
        return append("}");
    }
public:
    [[nodiscard]] static std::optional<std::string> serialize(const NativeJson& n,NativeJsonLimits limits={}){
        if(limits.depth>128)return {};
        NativeJsonWriter w;
        w.lim_=limits;
        if(!w.write(n,0))return {};
        return std::move(w.out_);
    }
};
} // namespace mssv
