// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Group request preparation over the existing epoch-scoped native view.
// Never trust a recycled client ID or submit a second transport request.
#pragma once
#include "mssv/ranking_user.h"
#include "mssv/native_ts_client_view.h"
#include "mssv/ts_base_requests.h"
namespace mssv::ranking {
struct RankingGroupTarget {
    std::uint64_t epoch;
    ts::catalog::ClientId client;
    ts::catalog::ClientDbId database;
    ts::catalog::Uid uid;
};
inline std::optional<RankingGroupTarget> group_target(const NativeTsClientView& view,
    std::uint64_t epoch,const TSUser& user) {
    if(!epoch||!user.ClientID.value||!user.UserID.valid())return {};
    auto row=view.find(epoch,user.ClientID.value);
    if(!row||!row->db_id||row->uid!=user.UserID.value)return {};
    return RankingGroupTarget{epoch,user.ClientID,ts::catalog::ClientDbId{row->db_id},user.UserID};
}
inline bool group_target_current(const NativeTsClientView& view,const RankingGroupTarget& target) {
    if(!target.epoch||!target.client.value||!target.database.value||!target.uid.valid())return false;
    auto row=view.find(target.epoch,target.client.value);
    return row&&row->db_id==target.database.value&&row->uid==target.uid.value;
}
inline std::optional<ts::NativeBaseRequest> ranking_group_list(const NativeTsClientView& view,
    const RankingGroupTarget& target) {
    if(!group_target_current(view,target))return {};
    return ts::base_commands::server_groups(target.database);
}
// The caller must pass explicit authorization and current allowed group IDs;
// a stale plan or incomplete query result never implies permission to mutate.
inline std::optional<ts::NativeBaseRequest> ranking_group_mutation(const NativeTsClientView& view,
    const RankingGroupTarget& target,ts::catalog::ServerGroupId group,bool add,
    bool authorized,std::span<const ts::catalog::ServerGroupId> allowed) {
    if(!authorized||!group.value||allowed.size()>256||
       std::find(allowed.begin(),allowed.end(),group)==allowed.end()||
       !group_target_current(view,target))return {};
    return ts::base_commands::group_client(add,group,target.database);
}
} // namespace mssv::ranking
