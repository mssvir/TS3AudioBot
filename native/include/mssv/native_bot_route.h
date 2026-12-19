// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_ROUTE_H
#define MSSV_NATIVE_BOT_ROUTE_H
#include "mssv/native_bot_catalog.h"
#include <charconv>

namespace mssv::ts {
// Offline recognition of three read-only legacy API commands. This is
// deliberately not the general managed AST parser or an HTTP listener.
// The caller must pass the original origin-form target, not a decoded
// path supplied by a proxy. Never normalize or decode it a second time.
enum class BotRouteStatus { ready,malformed,unsupported,method_not_allowed };
enum class BotRouteKind { list,info,template_info };
struct BotRoute {
    BotRouteStatus status=BotRouteStatus::malformed;
    BotRouteKind kind=BotRouteKind::list;
    std::size_t id=0;
    std::array<char,128> name{};
    std::size_t name_size=0;
    // Owns decoded argument bytes. No view into the raw HTTP request.
    [[nodiscard]] std::string_view template_name() const noexcept
    {return {name.data(),name_size};}
};
namespace bot_route_detail {
inline int hex(char c) noexcept
{
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
inline bool decode_name(std::string_view raw,BotRoute& out) noexcept
{
    if(raw.empty())return false;
    for(std::size_t i=0;i<raw.size();++i){
        char ch=raw[i];
        if(ch=='%'){
            if(raw.size()-i<3)return false;
            const auto high=hex(raw[i+1]),low=hex(raw[i+2]);
            if(high<0||low<0)return false;
            ch=static_cast<char>(high*16+low);i+=2;
        }else if(ch=='/'||ch=='('||ch==')'||ch=='"'||ch=='\''||ch=='\\')
            return false; // no raw structural or quoted argument grammar
        if(out.name_size==out.name.size())return false;
        out.name[out.name_size++]=ch;
    }
    // Decoded slash/parentheses are literal name bytes, never commands
    // or filesystem paths. Reject controls and invalid UTF-8.
    return bot_catalog_detail::valid_text(out.template_name(),out.name.size());
}
}
[[nodiscard]] inline BotRoute parse_bot_route(std::string_view method,
    std::string_view target) noexcept
{
    using S=BotRouteStatus;
    using K=BotRouteKind;
    if(method!="GET")return {S::method_not_allowed};
    constexpr std::string_view prefix="/api/";
    constexpr std::string_view use="/api/bot/use/";
    constexpr std::string_view suffix="/(/bot/info)";
    constexpr std::string_view info="/api/bot/info/template/";
    if(target.empty()||target.size()>1024||target.front()!='/')return {};
    for(const unsigned char c:target)
        if(c<=0x20||c>=0x7f||c=='?'||c=='#'||c=='\\')return {};
    // Validate percent syntax even for unsupported commands; no percent
    // escapes may manufacture path separators or nested command syntax.
    for(std::size_t i=0;i<target.size();++i)
        if(target[i]=='%'){
            if(target.size()-i<3||bot_route_detail::hex(target[i+1])<0||
                bot_route_detail::hex(target[i+2])<0)return {};
            i+=2;
        }
    if(!target.starts_with(prefix))return {S::unsupported};
    if(target=="/api/bot/list")return {S::ready,K::list};
    if(target.starts_with(info)){
        BotRoute out{S::ready,K::template_info};
        if(!bot_route_detail::decode_name(target.substr(info.size()),out))return {};
        return out;
    }
    if(target.starts_with(use)){
        const auto rest=target.substr(use.size());
        const auto slash=rest.find('/');
        if(slash==std::string_view::npos||slash==0)return {};
        if(rest.substr(slash)!=suffix)return {S::unsupported};
        const auto arg=rest.substr(0,slash);
        for(const auto c:arg)if(c<'0'||c>'9')return {};
        std::int32_t id=0;
        const auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),id);
        if(parsed.ec!=std::errc{}||parsed.ptr!=arg.data()+arg.size())return {};
        BotRoute out{S::ready,K::info};
        out.id=static_cast<std::size_t>(id);return out;
    }
    return {S::unsupported};
}
} // namespace mssv::ts
#endif
