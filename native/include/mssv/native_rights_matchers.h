// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of Rights/ExecuteContext.cs and Rights/Matchers/*.cs matching semantics.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/permission_match.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace mssv {
// Address bytes and IPv6 zone must come from an actual normalized socket
// address, not client-controlled forwarding headers or raw text.
struct NativeRightsIp {
    enum class Family : std::uint8_t { v4=4,v6=6 };
    Family family=Family::v4;
    std::array<std::uint8_t,16> bytes{};
    std::uint32_t scope_id=0;
    [[nodiscard]] bool valid()const noexcept{
        if(family==Family::v6)return true;
        return family==Family::v4&&scope_id==0&&
            std::all_of(bytes.begin()+4,bytes.end(),[](auto b){return b==0;});
    }
    [[nodiscard]] bool operator==(const NativeRightsIp&)const noexcept=default;
};
struct NativeRightsContext {
    std::optional<std::string_view> host,bot,client_uid,api_token;
    std::span<const std::uint64_t> server_groups;
    std::optional<std::uint64_t> channel_group;
    std::optional<bool> is_api; // missing provenance never becomes "false"
    std::optional<NativeRightsIp> api_caller_ip;
    std::optional<std::uint32_t> visibility;
    std::span<const PermissionValue> permissions;
};
// A field that was not configured is different from an explicitly empty
// matcher. An empty configured matcher never matches.
struct NativeRightsMatchers {
    template<class T> using Field=std::optional<std::span<const T>>;
    Field<std::string_view> hosts,bots,client_uids,api_tokens;
    Field<std::uint64_t> server_groups,channel_groups;
    Field<std::uint32_t> visibilities;
    Field<NativeRightsIp> api_ips;
    Field<PermissionRule> permissions;
    std::optional<bool> is_api;
    [[nodiscard]] bool configured()const noexcept{
        return hosts||bots||client_uids||api_tokens||server_groups||
            channel_groups||visibilities||api_ips||permissions||is_api;
    }
};
namespace native_rights_match_detail {
template<class T>
[[nodiscard]] bool contains(std::span<const T> list,const T& value)noexcept{
    return std::find(list.begin(),list.end(),value)!=list.end();
}
template<class T>
[[nodiscard]] bool match(const std::optional<std::span<const T>>& field,const std::optional<T>& value)noexcept{
    return field&&value&&contains(*field,*value);
}
template<class T>
[[nodiscard]] bool bounded(const std::optional<std::span<const T>>& field)noexcept{
    return !field||field->size()<=512;
}
[[nodiscard]] inline bool valid_text(std::string_view s)noexcept{
    return !s.empty()&&s.size()<=4096&&s.find('\0')==s.npos;
}
[[nodiscard]] inline bool valid_text_field(const NativeRightsMatchers::Field<std::string_view>& field)noexcept{
    return bounded(field)&&(!field||std::all_of(field->begin(),field->end(),valid_text));
}
[[nodiscard]] inline bool valid_operator(PermissionCompare op)noexcept{
    switch(op){
        case PermissionCompare::equal:case PermissionCompare::not_equal:
        case PermissionCompare::greater:case PermissionCompare::greater_equal:
        case PermissionCompare::less:case PermissionCompare::less_equal:return true;
    }
    return false;
}
}
// Rules are OR-combined, matching RightsRule::Matches. Reject malformed
// declarations and ambiguous permission values before evaluating any matcher.
// Authentication and input provenance must be established by the caller.
[[nodiscard]] inline std::optional<bool> match_native_rights(
    const NativeRightsMatchers& m,const NativeRightsContext& c)noexcept{
    using namespace native_rights_match_detail;
    if(!valid_text_field(m.hosts)||!valid_text_field(m.bots)||!valid_text_field(m.client_uids)||
        !valid_text_field(m.api_tokens)||!bounded(m.server_groups)||!bounded(m.channel_groups)||
        !bounded(m.visibilities)||!bounded(m.api_ips)||!bounded(m.permissions)||
        c.server_groups.size()>4096||c.permissions.size()>4096)return {};
    if(m.api_ips)for(const auto& ip:*m.api_ips)if(!ip.valid())return {};
    if(c.api_caller_ip&&!c.api_caller_ip->valid())return {};
    if(m.permissions){
        for(std::size_t i=0;i<m.permissions->size();++i){
            const auto& rule=(*m.permissions)[i];
            if(!valid_operator(rule.op))return {};
            for(std::size_t j=0;j<i;++j)if((*m.permissions)[j].id==rule.id)return {};
        }
        // Managed context combines permission values before matching. An
        // unresolved duplicate is not equivalent to that trusted result.
        for(std::size_t i=0;i<c.permissions.size();++i)
            for(std::size_t j=0;j<i;++j)
                if(c.permissions[i].id==c.permissions[j].id)return {};
    }
    if(!m.configured())return true;
    if(match(m.hosts,c.host)||match(m.bots,c.bot)||match(m.client_uids,c.client_uid)||
        match(m.channel_groups,c.channel_group)||match(m.visibilities,c.visibility))return true;
    if(m.is_api&&c.is_api&&*m.is_api==*c.is_api)return true;
    if(c.is_api&&*c.is_api&&(match(m.api_tokens,c.api_token)||match(m.api_ips,c.api_caller_ip)))return true;
    if(m.server_groups)
        for(auto id:c.server_groups)if(contains(*m.server_groups,id))return true;
    if(m.permissions&&matches_permissions(c.permissions,*m.permissions))return true;
    return false;
}
// A failed predicate compilation invalidates the entire evaluation;
// never skip an invalid rule and continue with a less-specific grant.
template<std::size_t MaxRules>
[[nodiscard]] std::optional<std::array<bool,MaxRules>> resolve_native_rights_matches(
    std::span<const NativeRightsMatchers> rules,const NativeRightsContext& context)noexcept{
    if(rules.empty()||rules.size()>MaxRules)return {};
    std::array<bool,MaxRules> result{};
    for(std::size_t i=0;i<rules.size();++i){
        auto matched=match_native_rights(rules[i],context);
        if(!matched)return {};
        result[i]=*matched;
    }
    return result;
}
} // namespace mssv
