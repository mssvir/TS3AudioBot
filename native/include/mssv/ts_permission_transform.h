// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017 TSLib contributors
// Port of PermissionTransform and TsPermissionHelper. OSL-3.0.
#pragma once
#include "mssv/ts_protocol_catalog.h"
#include "mssv/permission_match.h"
#include <limits>
#include <map>
#include <span>
#include <vector>
#include <string>
namespace mssv::ts::catalog {
class PermissionTransform {
    std::vector<TsPermission> names_;
    std::map<TsPermission,std::uint16_t> ids_;
public:
    // The server supplies the ID->logical-name table. Missing and unknown
    // names remain absent rather than accidentally becoming permission 0.
    [[nodiscard]] bool load(std::span<const TsPermission> names){
        if(names.size()>65536)return false;
        std::vector<TsPermission> next(names.begin(),names.end());
        std::map<TsPermission,std::uint16_t> ids;
        for(std::size_t i=0;i<names.size();++i){
            auto p=names[i];
            if(p==TsPermission::undefined||p==TsPermission::unknown)continue;
            if(permission_name(p).empty()||!ids.emplace(p,static_cast<std::uint16_t>(i)).second)return false;
        }
        names_.swap(next);ids_.swap(ids);return true;
    }
    [[nodiscard]] std::optional<std::uint16_t> id(TsPermission permission)const noexcept{
        auto i=ids_.find(permission);if(i==ids_.end())return {};return i->second;
    }
    [[nodiscard]] std::optional<TsPermission> name(std::uint16_t id)const noexcept{
        if(id>=names_.size())return {};
        auto p=names_[id];if(p==TsPermission::unknown||p==TsPermission::undefined)return {};return p;
    }
};
struct PermissionArgument{std::string key,value;};
[[nodiscard]] inline std::optional<PermissionArgument> permission_argument(
    TsPermission p,const PermissionTransform* table=nullptr){
    if(p==TsPermission::unknown||p==TsPermission::undefined)return {};
    if(!table){auto name=permission_name(p);if(name.empty())return {};return PermissionArgument{"permsid",std::string(name)};}
    auto id=table->id(p);if(!id)return {};return PermissionArgument{"permid",std::to_string(*id)};
}
struct PermissionOverview {
    TsPermission permission;
    PermissionType type;
    std::int32_t value=0;
    bool negated=false,skip=false;
};
[[nodiscard]] inline std::optional<PermissionOverview> combine_permission(PermissionOverview a,PermissionOverview b)noexcept{
    if(a.permission!=b.permission)return {};
    auto valid=[](PermissionType t){
        return t==PermissionType::ServerGroup||t==PermissionType::GlobalClient||t==PermissionType::Channel||
            t==PermissionType::ChannelGroup||t==PermissionType::ChannelClient;
    };
    if(!valid(a.type)||!valid(b.type))return {};
    auto max=[&]{return a.value>b.value?a:b;};
    using P=PermissionType;
    switch(a.type){
        case P::ServerGroup:
            switch(b.type){
                case P::ServerGroup:
                    if(a.negated&&b.negated)return a.value<b.value?a:b;
                    if(b.negated)return b;
                    return max();
                case P::GlobalClient:case P::ChannelClient:return b;
                case P::Channel:case P::ChannelGroup:return a.skip?a:b;
                default:return {};
            }
        case P::GlobalClient:
            switch(b.type){
                case P::ServerGroup:return combine_permission(b,a);
                case P::GlobalClient:return max();
                case P::Channel:case P::ChannelGroup:return a.skip?a:b;
                case P::ChannelClient:return b;
                default:return {};
            }
        case P::Channel:
            switch(b.type){
                case P::ServerGroup:case P::GlobalClient:return combine_permission(b,a);
                case P::Channel:return max();
                case P::ChannelGroup:case P::ChannelClient:return b;
                default:return {};
            }
        case P::ChannelGroup:return b.type==P::ChannelGroup?max():b.type==P::ChannelClient?b:a;
        case P::ChannelClient:return b.type==P::ChannelClient?max():a;
        default:return {};
    }
}
// Reproduces managed ordered fold. The caller must pass the authenticated
// server's overview in the original order; no invented permission defaults.
[[nodiscard]] inline std::optional<std::vector<mssv::PermissionValue>> resolve_permission_overview(
    std::span<const PermissionOverview> values){
    if(values.size()>65536)return {};
    std::map<TsPermission,PermissionOverview> resolved;
    for(auto& row:values){
        if(row.permission==TsPermission::undefined||row.permission==TsPermission::unknown||permission_name(row.permission).empty())return {};
        if(!combine_permission(row,row))return {};
        auto [i,inserted]=resolved.emplace(row.permission,row);
        if(!inserted){auto merged=combine_permission(i->second,row);if(!merged)return {};i->second=*merged;}
    }
    std::vector<mssv::PermissionValue> result;result.reserve(resolved.size());
    for(auto& [key,row]:resolved)result.push_back({static_cast<std::uint32_t>(key),row.value});
    return result;
}
} // namespace mssv::ts::catalog
