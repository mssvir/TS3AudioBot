// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Owner-local activity accounting. An interval is counted only between
// admitted observations of the same UID and channel; no offline time credit.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
struct ChannelActivityUser {
    ChannelId channel;
    std::int64_t online_ms=0;
};
class ChannelActivity {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    std::optional<Time> last_;
    std::map<std::string,ChannelActivityUser,std::less<>> users_;
    std::map<ChannelId,std::int64_t> totals_;
    std::map<ClientId,std::string> active_;
    static constexpr std::size_t max_records=16000;
public:
    void disconnect(){last_.reset();active_.clear();}
    bool observe(std::span<const RankingClient> rows,Time now,
        std::chrono::milliseconds max_gap=std::chrono::seconds{15}) {
        if(max_gap.count()<=0||(last_&&now<*last_)||!valid_ranking_snapshot(rows))return false;
        auto users=users_;
        auto totals=totals_;
        std::map<ClientId,std::string> active;
        std::int64_t elapsed=0;
        if(last_&&now-*last_<=max_gap)elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now-*last_).count();
        std::set<std::string,std::less<>> seen;
        for(const auto& row:rows) {
            if(!row.full)continue;
            if(!seen.insert(row.uid.value).second)return false;
            active.emplace(row.id,row.uid.value);
            auto it=users.find(row.uid.value);
            if(it==users.end()) {
                if(users.size()>=max_records)return false;
                it=users.emplace(row.uid.value,ChannelActivityUser{row.channel,0}).first;
            }
            auto prior=active_.find(row.id);
            if(prior!=active_.end()&&prior->second==row.uid.value&&it->second.channel==row.channel&&elapsed) {
                auto total=totals.find(row.channel);
                if(total==totals.end()) {
                    if(totals.size()>=max_records)return false;
                    total=totals.emplace(row.channel,0).first;
                }
                if(it->second.online_ms>std::numeric_limits<std::int64_t>::max()-elapsed||
                   total->second>std::numeric_limits<std::int64_t>::max()-elapsed)return false;
                it->second.online_ms+=elapsed;
                total->second+=elapsed;
            }
            it->second.channel=row.channel;
        }
        users_.swap(users);
        totals_.swap(totals);
        active_.swap(active);
        last_=now;
        return true;
    }
    const auto& users()const noexcept{return users_;}
    const auto& totals()const noexcept{return totals_;}
    std::vector<std::pair<ChannelId,std::int64_t>> top(std::size_t n=5)const {
        std::vector<std::pair<ChannelId,std::int64_t>> result(totals_.begin(),totals_.end());
        auto order=[](const auto& a,const auto& b){return a.second==b.second?a.first<b.first:a.second>b.second;};
        if(n<result.size()) {
            std::partial_sort(result.begin(),result.begin()+static_cast<std::ptrdiff_t>(n),result.end(),order);
            result.resize(n);
        } else std::sort(result.begin(),result.end(),order);
        return result;
    }
};
} // namespace mssv::ranking
