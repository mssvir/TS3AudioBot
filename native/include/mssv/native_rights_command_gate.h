// Licensed under OSL-3.0. Owner-side, fail-closed rights policy adapter.
// Caller owns authenticated transport provenance and complete observations.
#pragma once
#include "mssv/native_rights_policy.h"
#include "mssv/native_web_api.h"
#include <arpa/inet.h>
#include <charconv>
namespace mssv {
inline std::optional<NativeRightsIp> native_rights_numeric_ip(std::string_view source){
    if(source.empty()||source.size()>128||source.find('\0')!=source.npos)return {};
    NativeRightsIp ip;
    auto percent=source.find('%');
    auto address=source.substr(0,percent);
    std::string text(address);
    if(percent==source.npos&&inet_pton(AF_INET,text.c_str(),ip.bytes.data())==1)return ip;
    ip.family=NativeRightsIp::Family::v6;
    ip.bytes={};
    if(inet_pton(AF_INET6,text.c_str(),ip.bytes.data())!=1)return {};
    if(percent!=source.npos){
        auto scope=source.substr(percent+1);
        auto r=std::from_chars(scope.data(),scope.data()+scope.size(),ip.scope_id);
        if(scope.empty()||r.ec!=std::errc{}||r.ptr!=scope.data()+scope.size()||!ip.scope_id)return {};
    }
    return ip;
}
// No global singleton or mutable permissions on a command handler.
// Each invocation captures one immutable policy and one granted mask,
// including nested eval and alias dispatch. A failed reload disables
// subsequent invocations, rather than silently retaining obsolete grants.
class NativeRightsCommandGate {
public:
    using Policy=NativeRightsPolicy<>;
    using Evidence=Policy::Evidence;
private:
    std::shared_ptr<const Policy> active_;
    static bool valid_budget(std::size_t budget)noexcept{return budget>0&&budget<=4096;}
public:
    bool reload(std::string_view source,std::span<const std::string_view> registered){
        try{
            auto policy=Policy::load(source,registered,[](auto name)->std::optional<std::uint32_t>{
                auto p=ts::catalog::permission_by_name(name);
                if(!p||*p==ts::catalog::TsPermission::unknown||*p==ts::catalog::TsPermission::undefined)return {};
                return static_cast<std::uint32_t>(*p);
            },native_rights_numeric_ip);
            if(policy){active_=std::make_shared<const Policy>(std::move(*policy));return true;}
        }catch(...){}
        active_.reset();return false;
    }
    void revoke()noexcept{active_.reset();}
    [[nodiscard]] bool ready()const noexcept{return bool(active_);}
    [[nodiscard]] NativeCommandResult execute_ts(const NativeCommandDispatcher& dispatcher,
        const NativeClientCall& call,NativeRightsContext trusted,Evidence evidence,
        bool authenticated,std::size_t budget,CommandFilter filter=CommandFilter::ic3)const{
        using E=NativeCommandError;using R=NativeCommandResult;
        auto policy=active_;
        if(!policy||!authenticated||!valid_budget(budget)||!call.client_id||!call.client_id->value||
            !call.database_id||!call.database_id->value||!call.client_uid.valid()||
            call.client_uid.value=="anonymous"||call.client_uid.value=="serveradmin"||
            !call.visibility||!call.text_message.starts_with(u"!"))return R::failure(E::unauthorized);
        // Only the admitted event supplies these fields; do not retain
        // arbitrary API-specific identity or spoofable caller metadata.
        trusted.api_token.reset();trusted.api_caller_ip.reset();
        call.apply_trusted_ts_context(trusted);
        evidence.uid=true;evidence.server_groups=call.server_groups.has_value();
        evidence.channel_group=call.channel_group.has_value();evidence.visibility=true;
        const auto granted=policy->evaluate_complete(trusted,evidence);
        if(!granted)return R::failure(E::missing_context);
        NativeCommandContext context;
        context.filter=filter;context.remaining_complexity=budget;
        context.origin=NativeCommandContext::Origin::teamspeak;context.invoker_uid=call.client_uid.value;
        context.authorize=[policy,mask=*granted](std::u16string_view name){
            auto utf=native_utf16_to_utf8(name);return utf&&policy->permits_mask(mask,*utf);
        };
        return dispatcher.execute(call.text_message,context);
    }
    // The NativeWebApi adapter has already authenticated its principal.
    // The remote numeric address must be the actual accepted peer, not an
    // X-Forwarded-For value. API call metadata never retains plaintext tokens:
    // token-dependent policies therefore fail closed at this adapter.
    [[nodiscard]] NativeWebApi::Rights api_rights(NativeRightsIp peer,
        std::optional<std::string> host={},std::optional<std::string> bot={})const{
        auto policy=active_;
        return [policy,peer,host=std::move(host),bot=std::move(bot)](const NativeApiCall& call,std::u16string_view name){
            if(!policy||!peer.valid()||!call.client_uid.valid())return false;
            NativeRightsContext context;context.is_api=true;context.api_caller_ip=peer;
            context.client_uid=call.client_uid.value;
            if(host)context.host=*host;
            if(bot)context.bot=*bot;
            Evidence e{};e.host=host.has_value();e.bot=bot.has_value();e.uid=true;e.api_ip=true;
            // Group/permission/visibility do not exist on an API principal;
            // the absence is known, not a failed TeamSpeak lookup.
            e.server_groups=e.channel_group=e.visibility=e.permissions=true;
            auto mask=policy->evaluate_complete(context,e);auto right=native_utf16_to_utf8(name);
            return mask&&right&&policy->permits_mask(*mask,*right);
        };
    }
};
}
