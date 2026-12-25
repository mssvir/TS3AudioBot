// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Legacy ranking import and serialized module-cycle state, without live
// activation or cross-database writes.
#pragma once
#include "mssv/ranking_policy.h"
#include <charconv>
namespace mssv::ranking {
struct LegacyRankUser {
    Uid uid;
    std::string name,nickname;
    std::int64_t time_seconds=0,online_ticks=0,last_update=0;
    bool afk=false,no_afk=false,alone=false,update_time=false;
    ServerGroupId rank_group,rank_group_int;
};
inline std::optional<std::vector<LegacyRankUser>> decode_legacy_rank_export(
    std::string_view bytes,std::int64_t now) {
    if(bytes.size()>8*1024*1024||now<0||now>max_datetime_ticks)return {};
    auto root=NativeJsonParser::parse(bytes);
    if(!root)return {};
    auto data=root->member("data");
    auto array=data?std::get_if<NativeJson::Array>(&data->value):nullptr;
    if(!array||array->size()>16000)return {};
    std::map<std::string,LegacyRankUser,std::less<>> unique;
    for(const auto& item:*array) {
        auto uid_node=item.member("uid"),name_node=item.member("name"),time_node=item.member("time");
        auto uid=uid_node?std::get_if<std::string>(&uid_node->value):nullptr;
        auto name=name_node?std::get_if<std::string>(&name_node->value):nullptr;
        auto seconds=time_node?std::get_if<std::int64_t>(&time_node->value):nullptr;
        if(!uid||!Uid{*uid}.valid()||!name||name->size()>512||!native_utf8_to_utf16(*name)||
           !seconds||*seconds<0||*seconds>std::numeric_limits<std::int32_t>::max())return {};
        LegacyRankUser row{Uid{*uid},*name,*name,*seconds,*seconds*10000000LL,now,
            false,false,false,false,ServerGroupId{},ServerGroupId{}};
        auto old=unique.find(*uid);
        if(old==unique.end())unique.emplace(*uid,std::move(row));
        else if(row.time_seconds>old->second.time_seconds)old->second=std::move(row);
    }
    std::vector<LegacyRankUser> result;
    result.reserve(unique.size());
    for(auto& [key,row]:unique){(void)key;result.push_back(std::move(row));}
    return result;
}
// Parse a strict nonnegative invariant subset of managed TimeSpan:
// d.hh:mm:ss[.fffffff] or hh:mm:ss[.fffffff]. Reject ambiguous locale input.
inline std::optional<std::int64_t> legacy_rank_duration(std::string_view value) {
    if(value.empty()||value.size()>40)return {};
    auto number=[](std::string_view s)->std::optional<std::int64_t>{
        if(s.empty()||std::any_of(s.begin(),s.end(),[](char c){return c<'0'||c>'9';}))return {};
        std::int64_t n=0;
        auto r=std::from_chars(s.data(),s.data()+s.size(),n);
        if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())return {};
        return n;
    };
    auto first=value.find(':');
    if(first==value.npos)return {};
    auto second=value.find(':',first+1);
    if(second==value.npos||value.find(':',second+1)!=value.npos)return {};
    auto hourpart=value.substr(0,first),secondpart=value.substr(second+1);
    auto dot=hourpart.find('.');
    std::int64_t days=0;
    if(dot!=hourpart.npos) {
        auto n=number(hourpart.substr(0,dot));
        if(!n)return {};
        days=*n;hourpart.remove_prefix(dot+1);
    }
    auto hours=number(hourpart),minutes=number(value.substr(first+1,second-first-1));
    auto fraction=secondpart.find('.');
    auto seconds=number(secondpart.substr(0,fraction));
    if(!hours||!minutes||!seconds||*hours>23||*minutes>59||*seconds>59)return {};
    constexpr std::int64_t day_ticks=864000000000LL;
    if(days>std::numeric_limits<std::int64_t>::max()/day_ticks)return {};
    const auto whole=days*day_ticks;
    auto part=(*hours*3600+*minutes*60+*seconds)*10000000LL;
    if(fraction!=secondpart.npos) {
        auto digits=secondpart.substr(fraction+1);
        auto n=number(digits);
        if(!n||digits.size()>7)return {};
        auto scaled=*n;
        for(auto k=digits.size();k<7;++k)scaled*=10;
        part+=scaled;
    }
    if(whole>std::numeric_limits<std::int64_t>::max()-part)return {};
    return whole+part;
}
inline std::optional<LegacyRankUser> legacy_rank_edit(const LegacyRankUser& user,
    const RankingClient& actor,std::string_view duration,std::int64_t now,
    const Constants& conf,bool authorized) {
    if(!authorized||!actor.full||!actor.uid.valid()||!conf.admin_group.value||
       !has_group(actor,conf.admin_group)||!user.uid.valid()||now<0||now>max_datetime_ticks)return {};
    auto ticks=legacy_rank_duration(duration);
    if(!ticks)return {};
    auto next=user;
    next.online_ticks=*ticks;next.last_update=now;next.update_time=true;
    return next;
}
enum class RankingCycleTask {afk,online_counter,daily_reset,statistics,user_status};
struct RankingCycleTicket {
    std::uint64_t generation,cycle;
    RankingCycleTask task;
    bool operator==(const RankingCycleTicket&)const=default;
};
// Serial owner state machine. Completion must echo the ticket; stop
// invalidates pending work. Owner cancels/drains actual async operations.
class RankingCycle {
    using Clock=std::chrono::steady_clock;
    static constexpr std::array sequence{RankingCycleTask::afk,RankingCycleTask::online_counter,
        RankingCycleTask::daily_reset,RankingCycleTask::statistics,RankingCycleTask::user_status};
    std::uint64_t generation_=0,cycle_=0;
    std::size_t step_=0;
    bool running_=false;
    std::optional<RankingCycleTicket> pending_;
    Clock::time_point due_{};
    std::chrono::minutes interval_{2};
public:
    bool start(std::uint64_t generation,Clock::time_point now,std::chrono::minutes interval) {
        if(running_||!generation||generation<=generation_||interval.count()<=0||
           interval>std::chrono::hours{24})return false;
        generation_=generation;cycle_=1;step_=0;due_=now;interval_=interval;
        pending_.reset();running_=true;return true;
    }
    void stop()noexcept{running_=false;pending_.reset();}
    std::optional<RankingCycleTicket> next(Clock::time_point now) {
        if(!running_||pending_||now<due_||step_>=sequence.size())return {};
        pending_=RankingCycleTicket{generation_,cycle_,sequence[step_]};
        return pending_;
    }
    bool complete(const RankingCycleTicket& ticket,bool success,Clock::time_point now) {
        if(!running_||!pending_||*pending_!=ticket||now<due_)return false;
        pending_.reset();
        if(success&&++step_<sequence.size())return true;
        if(cycle_==std::numeric_limits<std::uint64_t>::max()){stop();return true;}
        if(now>Clock::time_point::max()-interval_){stop();return true;}
        ++cycle_;step_=0;due_=now+interval_;
        return true;
    }
};
} // namespace mssv::ranking
