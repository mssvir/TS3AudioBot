// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native port of Helper/TextUtil.cs. Durations use 100 ns ticks.
#pragma once
#include "mssv/native_resource_playlist.h"
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
namespace mssv {
enum class NativeAnswer {unknown,yes,no};
namespace native_text_util_detail {
inline char lower(char c)noexcept{return c>='A'&&c<='Z'?static_cast<char>(c+('a'-'A')):c;}
inline bool starts_icase(std::string_view s,std::string_view prefix)noexcept{
    if(s.size()<prefix.size())return false;
    for(std::size_t i=0;i<prefix.size();++i)if(lower(s[i])!=lower(prefix[i]))return false;
    return true;
}
inline bool digit(char c)noexcept{return c>='0'&&c<='9';}
inline bool space(char c)noexcept{return c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f'||c=='\v';}
inline std::string_view trim(std::string_view s)noexcept{
    while(!s.empty()&&space(s.front()))s.remove_prefix(1);
    while(!s.empty()&&space(s.back()))s.remove_suffix(1);
    return s;
}
inline std::optional<long double> decimal(std::string_view s,bool fraction,bool signed_value=true)noexcept{
    s=trim(s);if(s.empty())return {};
    bool negative=false;
    if(signed_value&&(s.front()=='-'||s.front()=='+')){negative=s.front()=='-';s.remove_prefix(1);}
    long double value=0,place=0.1L;bool dot=false,any=false;
    for(char c:s){
        if(c=='.'&&fraction&&!dot){dot=true;continue;}
        if(!digit(c))return {};
        any=true;
        if(dot){value+=(c-'0')*place;place/=10;}
        else{value=value*10+(c-'0');if(value>1e20L)return {};}
    }
    if(!any)return {};
    return negative?-value:value;
}
inline std::optional<ResourceTicks> ticks(long double seconds)noexcept{
    const auto value=seconds*10000000.L;
    constexpr long double limit=9223372036854775808.L;
    if(!std::isfinite(value)||value>=limit||value< -limit)return {};
    return ResourceTicks(static_cast<std::int64_t>(value));
}
inline std::optional<ResourceTicks> simple(std::string_view s)noexcept{
    constexpr std::array<std::string_view,5> units{"d","h","m","s","ms"};
    constexpr std::array<long double,5> scales{86400,3600,60,1,0.001L};
    int previous=-1;long double total=0;
    while(!s.empty()){
        std::size_t p=0;while(p<s.size()&&digit(s[p]))++p;
        if(!p||p==s.size())return {};
        auto number=decimal(s.substr(0,p),false,false);
        if(!number||*number>2147483647.L)return {};
        s.remove_prefix(p);int unit=-1;
        if(s.starts_with("ms"))unit=4;
        else for(int j=0;j<4;++j)if(s.starts_with(units[j])){unit=j;break;}
        if(unit<=previous)return {};
        previous=unit;s.remove_prefix(units[unit].size());total+=*number*scales[unit];
    }
    return ticks(total);
}
inline std::optional<ResourceTicks> digital(std::string_view s)noexcept{
    auto colon=s.find(':');
    if(colon==s.npos){auto seconds=decimal(s,true);return seconds?ticks(*seconds):std::nullopt;}
    auto minutes=decimal(s.substr(0,colon),false);
    auto seconds=decimal(s.substr(colon+1),true);
    if(!minutes||!seconds||*minutes< -2147483648.L||*minutes>2147483647.L)return {};
    return ticks(*minutes*60+*seconds);
}
inline std::optional<ResourceTicks> xml(std::string_view s)noexcept{
    s=trim(s);bool negative=false;
    if(s.starts_with("-")){negative=true;s.remove_prefix(1);}
    if(!s.starts_with("P"))return {};
    s.remove_prefix(1);
    bool time=false,any=false,time_value=false;int previous=-1;
    std::array<long double,6> values{};
    while(!s.empty()){
        if(s.front()=='T'&&!time){time=true;s.remove_prefix(1);continue;}
        std::size_t p=0;bool dot=false;
        while(p<s.size()&&(digit(s[p])||(s[p]=='.'&&!dot))){if(s[p]=='.')dot=true;++p;}
        if(!p||p==s.size())return {};
        char unit=s[p];int index=-1;
        if(!time){if(unit=='Y')index=0;else if(unit=='M')index=1;else if(unit=='D')index=2;}
        else{if(unit=='H')index=3;else if(unit=='M')index=4;else if(unit=='S')index=5;}
        if(index<=previous||(dot&&index!=5))return {};
        auto n=decimal(s.substr(0,p),index==5,false);if(!n)return {};
        values[index]=*n;previous=index;any=true;if(time)time_value=true;
        s.remove_prefix(p+1);
    }
    if(!any||(time&&!time_value))return {};
    // XSD TimeSpan convention: 365-day years and 30-day remaining months.
    auto years=values[0]+std::floor(values[1]/12);
    auto days=years*365+std::fmod(values[1],12.L)*30+values[2];
    auto seconds=days*86400+values[3]*3600+values[4]*60+values[5];
    return ticks(negative?-seconds:seconds);
}
}
inline NativeAnswer native_get_answer(std::string_view answer)noexcept{
    using namespace native_text_util_detail;
    if(starts_icase(answer,"!y"))return NativeAnswer::yes;
    if(starts_icase(answer,"!n"))return NativeAnswer::no;
    return NativeAnswer::unknown;
}
inline std::string_view native_extract_url_from_bb(std::string_view link)noexcept{
    using namespace native_text_util_detail;
    // The managed precheck is case-sensitive, but its regex is not.
    if(link.find("[URL]")==link.npos)return link;
    for(std::size_t p=0;p<link.size();++p){
        if(!starts_icase(link.substr(p),"[url]"))continue;
        auto start=p+5;
        for(std::size_t end=start;end<link.size()&&link[end]!='\n';++end)
            if(end>start&&starts_icase(link.substr(end),"[/url]"))return link.substr(start,end-start);
    }
    return link;
}
inline std::string_view native_strip_quotes(std::string_view value,bool throw_if_invalid=false){
    if(value.size()>1&&value.front()=='"'&&value.back()=='"')return value.substr(1,value.size()-2);
    if(throw_if_invalid)throw std::invalid_argument("The string is not properly quoted");
    return value;
}
// Unbiased rejection sampling rather than the old scaled-byte distribution.
inline std::optional<std::string> native_generate_token(std::size_t length){
    if(length>4096)return {};
    constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    struct Random{std::array<unsigned char,128> bytes{};~Random(){OPENSSL_cleanse(bytes.data(),bytes.size());}} random;
    std::string result;result.reserve(length);
    while(result.size()<length){
        if(RAND_bytes(random.bytes.data(),static_cast<int>(random.bytes.size()))!=1){
            if(!result.empty())OPENSSL_cleanse(result.data(),result.size());
            return {};
        }
        for(unsigned char b:random.bytes)if(b<248){result.push_back(alphabet[b%62]);if(result.size()==length)break;}
    }
    return result;
}
inline std::optional<ResourceTicks> native_parse_time(std::string_view value)noexcept{
    if(value.size()>256)return {};
    using namespace native_text_util_detail;
    if(auto v=simple(value))return v;
    if(auto v=digital(value))return v;
    return xml(value);
}
inline std::optional<std::string> native_validate_time(std::string_view value){
    if(native_parse_time(value))return {};
    return "Value '"+std::string(value)+"' is not a valid time.";
}
} // namespace mssv
