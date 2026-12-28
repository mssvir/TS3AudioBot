// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Data-only external service adapters. All transport, credential selection,
// explicit endpoint admission and channel editing belong to the owner.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
inline std::optional<std::uint32_t> external_uint(const NativeJson* node) {
    if(!node)return {};
    if(auto p=std::get_if<std::int64_t>(&node->value)) {
        if(*p>=0&&*p<=std::numeric_limits<std::uint32_t>::max())return static_cast<std::uint32_t>(*p);
    } else if(auto p=std::get_if<std::uint64_t>(&node->value)) {
        if(*p<=std::numeric_limits<std::uint32_t>::max())return static_cast<std::uint32_t>(*p);
    } else if(auto p=std::get_if<std::string>(&node->value)) {
        if(p->empty()||p->size()>10)return {};
        std::uint32_t value=0;
        auto r=std::from_chars(p->data(),p->data()+p->size(),value);
        if(r.ec==std::errc{}&&r.ptr==p->data()+p->size())return value;
    }
    return {};
}
inline bool external_safe_text(std::string_view value,std::size_t max) {
    return !value.empty()&&value.size()<=max&&native_utf8_to_utf16(value).has_value()&&
        std::none_of(value.begin(),value.end(),[](unsigned char c){return c<32||c==127||c=='['||c==']';});
}
inline bool decimal_id(std::string_view id,std::size_t max=20) {
    return !id.empty()&&id.size()<=max&&std::all_of(id.begin(),id.end(),[](char c){return c>='0'&&c<='9';});
}
struct BattleMetricsStatus {
    std::uint32_t players,max_players,rank;
    std::string status;
};
inline std::optional<std::string> battlemetrics_endpoint(std::string_view id) {
    if(!decimal_id(id))return {};
    return "https://api.battlemetrics.com/servers/"+std::string(id)+"?include=player";
}
inline std::optional<BattleMetricsStatus> battlemetrics_decode(unsigned http,std::string_view bytes) {
    if(http<200||http>=300||bytes.size()>2*1024*1024)return {};
    auto root=NativeJsonParser::parse(bytes);
    if(!root)return {};
    auto data=root->member("data");
    auto attributes=data?data->member("attributes"):nullptr;
    if(!attributes)return {};
    auto players=external_uint(attributes->member("players"));
    auto max=external_uint(attributes->member("maxPlayers"));
    auto rank=external_uint(attributes->member("rank"));
    auto status_node=attributes->member("status");
    auto status=status_node?std::get_if<std::string>(&status_node->value):nullptr;
    if(!players||!max||!rank||!status||!external_safe_text(*status,32)||*players>100000||*max>100000)return {};
    return BattleMetricsStatus{*players,*max,*rank,*status};
}
inline std::optional<std::string> battlemetrics_channel_name(std::string_view name,
    const BattleMetricsStatus& value) {
    if(!external_safe_text(name,64)||!external_safe_text(value.status,32))return {};
    auto out=std::string(name)+" - Players: ("+std::to_string(value.players)+" / "+
        std::to_string(value.max_players)+") | "+value.status;
    auto utf16=native_utf8_to_utf16(out);
    if(!utf16||utf16->size()>80)return {};
    return out;
}
enum class Asset { btc,eth,gold,silver };
inline std::optional<std::string> crypto_endpoint(Asset asset) {
    std::string_view code;
    switch(asset) {
        case Asset::btc:code="BTC";break;
        case Asset::eth:code="ETH";break;
        case Asset::gold:code="GOLD";break;
        case Asset::silver:code="SILVER";break;
        default:return {};
    }
    return "https://north-industries.com/getcry.php?cry="+std::string(code);
}
inline std::optional<std::string> crypto_channel_name(unsigned http,std::string_view value) {
    if(http<200||http>=300||value.size()>256)return {};
    while(!value.empty()&&(value.front()==' '||value.front()=='\r'||value.front()=='\n'||value.front()=='\t'))value.remove_prefix(1);
    while(!value.empty()&&(value.back()==' '||value.back()=='\r'||value.back()=='\n'||value.back()=='\t'))value.remove_suffix(1);
    if(!external_safe_text(value,36))return {};
    return std::string(value)+" USD";
}
struct VoteEntry {std::string steam_id,nickname;std::uint32_t votes;};
// No hardcoded API key. A successful response is not proof of completeness;
// only the owner may admit a complete, current-month snapshot for removals.
inline std::optional<std::vector<VoteEntry>> decode_voters(unsigned http,std::string_view bytes) {
    if(http<200||http>=300||bytes.size()>2*1024*1024)return {};
    auto root=NativeJsonParser::parse(bytes);
    if(!root)return {};
    auto node=root->member("voters");
    auto array=node?std::get_if<NativeJson::Array>(&node->value):nullptr;
    if(!array||array->size()>16000)return {};
    std::vector<VoteEntry> result;
    std::set<std::string,std::less<>> seen;
    for(const auto& item:*array) {
        auto id_node=item.member("steamid"),name_node=item.member("nickname");
        auto id=id_node?std::get_if<std::string>(&id_node->value):nullptr;
        auto name=name_node?std::get_if<std::string>(&name_node->value):nullptr;
        auto votes=external_uint(item.member("votes"));
        if(!id||!decimal_id(*id)||!name||!external_safe_text(*name,512)||!votes||
           !seen.insert(*id).second)return {};
        result.push_back({*id,*name,*votes});
    }
    return result;
}
struct VoteGroupChange {
    std::optional<ServerGroupId> add;
    std::vector<ServerGroupId> remove;
};
// verified_votes must come from an explicitly verified Steam-to-UID link.
// A self-asserted Steam ID is insufficient to award a rank. Absence can
// authorize removal only when the owner has admitted a complete snapshot.
inline std::optional<VoteGroupChange> vote_group_change(const RankingClient& client,
    std::optional<std::uint32_t> verified_votes,bool complete,
    const std::array<ServerGroupId,4>& groups) {
    if(!client.full||!client.uid.valid()||!client.database_id.value||client.groups.size()>256)return {};
    std::set<ServerGroupId> allowed;
    for(auto g:groups)if(!g.value||!allowed.insert(g).second)return {};
    VoteGroupChange change;
    if(verified_votes&&*verified_votes>0) {
        const auto n=*verified_votes;
        auto desired=groups[n>=20?3:n>=10?2:n>=5?1:0];
        if(has_group(client,desired))return change;
        change.add=desired;
    } else if(!complete)return {};
    std::set<ServerGroupId> seen;
    for(auto group:client.groups)if(allowed.contains(group)&&seen.insert(group).second)
        change.remove.push_back(group);
    return change;
}
} // namespace mssv::ranking
