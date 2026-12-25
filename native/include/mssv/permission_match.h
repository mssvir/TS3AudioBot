// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstdint>
#include <span>
namespace mssv {
// Pure MatchPermission::Matches operation for already parsed rules and
// resolved TeamSpeak permissions. This is NOT the complete authorization
// engine: group resolution, rule precedence and token checks stay separate.
enum class PermissionCompare { equal, not_equal, greater, greater_equal, less, less_equal };
struct PermissionValue { std::uint32_t id; std::int32_t value; };
struct PermissionRule { std::uint32_t id; PermissionCompare op; std::int32_t value; };
constexpr bool permission_compare(std::int32_t lhs,PermissionCompare op,std::int32_t rhs) noexcept {
    switch(op){
        case PermissionCompare::equal:return lhs==rhs;
        case PermissionCompare::not_equal:return lhs!=rhs;
        case PermissionCompare::greater:return lhs>rhs;
        case PermissionCompare::greater_equal:return lhs>=rhs;
        case PermissionCompare::less:return lhs<rhs;
        case PermissionCompare::less_equal:return lhs<=rhs;
    }
    return false;
}
inline bool matches_permissions(std::span<const PermissionValue> values,std::span<const PermissionRule> rules) noexcept {
    // Managed parser rejects duplicate permission IDs. Refuse malformed rule
    // input rather than choosing an order or accidentally granting access.
    for(std::size_t i=0;i<rules.size();++i)
        for(std::size_t j=i+1;j<rules.size();++j)
            if(rules[i].id==rules[j].id)return false;
    for(const auto& v:values)for(const auto& r:rules)
        if(v.id==r.id&&permission_compare(v.value,r.op,r.value))return true;
    return false;
}
}
