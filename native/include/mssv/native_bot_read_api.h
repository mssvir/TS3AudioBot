// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_READ_API_H
#define MSSV_NATIVE_BOT_READ_API_H
#include "mssv/native_api_auth.h"
#include "mssv/native_bot_route.h"
#include "mssv/native_bot_json.h"

namespace mssv::ts {
// Offline dispatch only. The policy callback is a trusted adapter, not
// a parser for managed rights.toml. No implicit localhost/admin grant.
// All arguments borrow request/snapshot data synchronously. An active
// scope carries a generation so the policy can reject recycled IDs.
struct ApiReadScope {
    enum class Kind { global,active,offline_template } kind=Kind::global;
    std::optional<BotRegistration> registration;
    std::optional<std::string_view> name;
};
using ApiReadRight=bool(*)(void*,const ApiPrincipal&,std::string_view,
    const ApiReadScope&) noexcept;
enum class BotReadApiStatus {
    ready,unauthorized,forbidden,malformed,unsupported,method_not_allowed,
    not_found,unavailable,capacity,invalid_snapshot
};
struct BotReadApiResult {
    BotReadApiStatus status=BotReadApiStatus::invalid_snapshot;
    std::size_t size=0,required=0;
};
namespace bot_read_api_detail {
inline BotReadApiResult result(BotJsonResult json) noexcept
{
    using S=BotReadApiStatus;
    switch(json.status){
    case BotJsonStatus::ready:return {S::ready,json.size,json.required};
    case BotJsonStatus::capacity:return {S::capacity,0,json.required};
    case BotJsonStatus::unavailable:return {S::unavailable};
    default:return {S::invalid_snapshot};
    }
}
inline ApiReadScope scope(const ActiveBotView& item) noexcept
{return {ApiReadScope::Kind::active,item.registration,item.name};}
}
// Authenticate first; require explicit rights for every emitted record.
// A list requires cmd.bot.list globally AND in every returned scope.
// This conservative all-or-nothing rule prevents leaking other bots;
// it is not an assertion of exact managed rights.toml behavior.
// Selected info requires cmd.bot.use globally and cmd.bot.info on the
// resolved bot. Template info requires its command right both globally
// and on the resolved active/offline scope. Unknown IDs/names are reported
// only after the global command permission; callers must normalize
// external errors if their policy requires hiding existence.
// Inputs are a single stable owner-thread snapshot; policy must not mutate
// or reenter the owner. Never authorize a future action by numeric ID alone.
// No HTTP response/error mapping, TLS, persistence or mutation path here.
template<std::size_t Capacity=160>
[[nodiscard]] BotReadApiResult dispatch_bot_read_api(
    std::string_view method,std::string_view target,
    std::optional<std::string_view> authorization,bool allow_anonymous,
    ActiveApiTokenLookup lookup,void* token_context,
    ApiReadRight right,void* rights_context,
    std::span<const ActiveBotView> active,
    std::span<const OfflineBotTemplateView> templates,
    std::span<char> output) noexcept
{
    using S=BotReadApiStatus;
    using K=BotRouteKind;
    using Scope=ApiReadScope;
    const auto principal=authenticate_native_api(authorization,allow_anonymous,lookup,token_context);
    if(principal.status==ApiAuthStatus::denied)return {S::unauthorized};
    const auto route=parse_bot_route(method,target);
    switch(route.status){
    case BotRouteStatus::malformed:return {S::malformed};
    case BotRouteStatus::unsupported:return {S::unsupported};
    case BotRouteStatus::method_not_allowed:return {S::method_not_allowed};
    case BotRouteStatus::ready:break;
    default:return {S::malformed};
    }
    const auto permits=[&](std::string_view command,const Scope& scope){
        return right&&right(rights_context,principal,command,scope);
    };
    const Scope global{};
    std::string_view command;
    switch(route.kind){
    case K::list:command="cmd.bot.list";break;
    case K::info:command="cmd.bot.use";break;
    case K::template_info:command="cmd.bot.info.template";break;
    default:return {S::malformed};
    }
    if(!permits(command,global))return {S::forbidden};
    const auto catalog=project_bot_catalog<Capacity>(active,templates);
    if(catalog.status==BotCatalogStatus::unavailable)return {S::unavailable};
    if(catalog.status!=BotCatalogStatus::ready)return {S::invalid_snapshot};
    const auto resolve=[&](const PanelBotInfoView& item)->std::optional<Scope>{
        if(!item.id)return Scope{Scope::Kind::offline_template,{},item.name};
        for(const auto& bot:active)
            if(bot.registration.id==*item.id)return bot_read_api_detail::scope(bot);
        return std::nullopt;
    };
    if(route.kind==K::list){
        for(std::size_t i=0;i<catalog.count;++i){
            const auto scope=resolve(catalog.items[i]);
            if(!scope)return {S::invalid_snapshot};
            if(!permits(command,*scope))return {S::forbidden};
        }
        return bot_read_api_detail::result(serialize_bot_list(catalog,output));
    }
    const auto item=route.kind==K::info?catalog.by_id(route.id):
        catalog.by_template(route.template_name());
    if(!item)return {S::not_found};
    const auto scope=resolve(*item);
    if(!scope)return {S::invalid_snapshot};
    if(!permits(route.kind==K::info?"cmd.bot.info":command,*scope))return {S::forbidden};
    return bot_read_api_detail::result(serialize_bot_info(*item,output));
}
} // namespace mssv::ts
#endif
