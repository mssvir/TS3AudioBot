// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Owner-polled ranking policies. Inputs must be a complete, admitted snapshot
// from the current authenticated session. No command submission, timer thread,
// implicit permission changes, or plugin activation occurs in this module.
#pragma once
#include "mssv/ranking_constants.h"
#include "mssv/ranking_user.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <span>

namespace mssv::ranking {
using ts::catalog::ChannelId;
using ts::catalog::ClientId;
using ts::catalog::ClientDbId;
using ts::catalog::ServerGroupId;
using ts::catalog::Uid;
inline constexpr std::size_t ranking_max_clients=4096;
inline constexpr std::size_t ranking_max_daily_users=16000;
inline constexpr std::int64_t ticks_per_minute=600000000LL;
inline constexpr std::int64_t max_datetime_ticks=3155378975999999999LL;

struct RankingClient {
    ClientId id;
    ClientDbId database_id;
    ChannelId channel;
    Uid uid;
    std::string name,country;
    std::vector<ServerGroupId> groups;
    bool full=false;
    std::optional<std::chrono::milliseconds> idle;
};
inline bool has_group(const RankingClient& c,ServerGroupId g) {
    return std::find(c.groups.begin(),c.groups.end(),g)!=c.groups.end();
}
inline bool is_bot(const RankingClient& c,const Constants& conf) {
    return std::any_of(conf.bot_groups.begin(),conf.bot_groups.end(),
        [&](auto g){return has_group(c,g);});
}
inline bool valid_ranking_snapshot(std::span<const RankingClient> rows) {
    if(rows.size()>ranking_max_clients)return false;
    std::set<ClientId> ids;
    for(const auto& c:rows) {
        if(!c.id.value||!c.channel.value||c.groups.size()>256||
           c.name.size()>512||c.country.size()>32||c.uid.value.size()>128||
           !native_utf8_to_utf16(c.name)||!native_utf8_to_utf16(c.country)||
           !native_utf8_to_utf16(c.uid.value)||!ids.insert(c.id).second||
           (c.full&&(!c.database_id.value||!c.uid.valid()))||
           (c.idle&&c.idle->count()<0))return false;
    }
    return true;
}
// Unlike the managed ChannelManager's mixed-group predicate, exclude every
// known bot rather than treating a bot with one additional group as a human.
inline std::optional<std::size_t> channel_user_count(
    std::span<const RankingClient> rows,ChannelId channel,const Constants& conf) {
    if(!channel.value||!valid_ranking_snapshot(rows))return {};
    return static_cast<std::size_t>(std::count_if(rows.begin(),rows.end(),
        [&](const auto& c){return c.channel==channel&&c.full&&
            !is_bot(c,conf)&&!has_group(c,conf.no_afk_group);}));
}
inline std::optional<std::vector<ClientId>> channel_kick_candidates(
    std::span<const RankingClient> rows,ChannelId channel) {
    if(!channel.value||!valid_ranking_snapshot(rows))return {};
    std::vector<ClientId> result;
    for(const auto& c:rows)if(c.channel==channel)result.push_back(c.id);
    return result;
}
// Accept only numeric channel paths; hierarchical names require the owner
// resolver. No client move is sent from a presence callback here.
inline std::optional<ChannelId> alone_return_channel(std::string_view configured,
    bool alone,ChannelId current) {
    if(!alone||!current.value)return {};
    if(configured.starts_with('/'))configured.remove_prefix(1);
    auto destination=ChannelId::parse(configured);
    if(!destination||!destination->value||*destination==current)return {};
    return destination;
}

// Managed Math.Round uses midpoint-to-even, not std::round.
inline std::int64_t rounded_idle_minutes(std::chrono::milliseconds duration) {
    const auto n=duration.count();
    if(n<0)return -1;
    const auto minutes=n/60000;
    const auto remainder=n%60000;
    return minutes+(remainder>30000||(remainder==30000&&minutes%2!=0));
}
enum class AfkActionKind { warn, add_group, remove_group };
struct AfkAction {
    AfkActionKind kind;
    ClientId client;
    ClientDbId database_id;
    Uid uid;
    ServerGroupId group;
    std::string country;
    std::int64_t day;
};
class AfkPolicy {
    // Owner resets on session replacement. UID, rather than recyclable clid,
    // identifies the warned user. Confirmation is only after successful send.
    std::set<std::string,std::less<>> warned_;
    std::optional<std::int64_t> day_;
public:
    void reset() { warned_.clear();day_.reset(); }
    std::optional<std::vector<AfkAction>> plan(std::span<const RankingClient> rows,
        const Constants& conf,std::int64_t local_day) {
        if(local_day<0||!valid_ranking_snapshot(rows)||conf.afk_time.count()<5||
           !conf.afk_channel.value||!conf.no_afk_group.value)return {};
        if(day_&&local_day<*day_)return {};
        if(day_!=local_day){warned_.clear();day_=local_day;}
        std::map<ChannelId,std::size_t> counts;
        for(const auto& c:rows)if(!has_group(c,ServerGroupId{11}))++counts[c.channel];
        std::vector<AfkAction> result;
        for(const auto& c:rows) {
            if(!c.full||is_bot(c,conf)||!c.idle)continue;
            const auto idle=rounded_idle_minutes(*c.idle);
            const auto marked=has_group(c,conf.no_afk_group);
            auto add=[&](AfkActionKind kind){
                result.push_back({kind,c.id,c.database_id,c.uid,conf.no_afk_group,c.country,local_day});
            };
            if(marked) {
                if(idle<conf.afk_time.count())add(AfkActionKind::remove_group);
            } else if(c.channel!=conf.afk_channel&&counts[c.channel]>1) {
                if(idle>=conf.afk_time.count())add(AfkActionKind::add_group);
                else if(conf.send_afk_notice&&idle>=conf.afk_time.count()-5&&
                    warned_.size()<ranking_max_daily_users&&!warned_.contains(c.uid.value))
                    add(AfkActionKind::warn);
            }
        }
        return result;
    }
    bool confirm_warning(const AfkAction& action) {
        if(action.kind!=AfkActionKind::warn||day_!=action.day||!action.uid.valid()||
           warned_.size()>=ranking_max_daily_users)return false;
        warned_.insert(action.uid.value);
        return true;
    }
};

inline std::optional<ServerGroupId> rank_group(std::int64_t ticks,const Constants& conf) {
    if(ticks<0||conf.thresholds.empty())return {};
    std::int64_t previous=-1;
    std::set<ServerGroupId> seen;
    std::optional<ServerGroupId> selected;
    for(const auto& threshold:conf.thresholds) {
        const auto n=threshold.online.count();
        if(n<=previous||n>std::numeric_limits<std::int64_t>::max()/ticks_per_minute||
           !threshold.group.value||!seen.insert(threshold.group).second)return {};
        previous=n;
        if(!selected&&ticks<n*ticks_per_minute)selected=threshold.group;
    }
    return selected.value_or(conf.thresholds.back().group);
}
inline std::optional<int> user_level(std::int64_t ticks) {
    if(ticks<0)return {};
    return static_cast<int>(5.0*std::log10(1.0+static_cast<double>(ticks)/ticks_per_minute));
}
inline std::string format_online_time(std::int64_t ticks) {
    if(ticks<0)return {};
    auto seconds=ticks/10000000;
    auto days=seconds/86400;
    std::string result;
    auto append=[&](std::int64_t n,std::string_view unit){
        if(!n)return;
        if(!result.empty())result+=' ';
        result+=std::to_string(n);
        result+=' ';
        result+=unit;
        if(n>1)result+='s';
    };
    append(days/365,"year");
    append(days%365,"day");
    append(seconds/3600%24,"hour");
    append(seconds/60%60,"minute");
    append(seconds%60,"second");
    return result;
}
struct RankChange {
    ServerGroupId desired;
    std::vector<ServerGroupId> remove;
};
// All mutations require explicit owner authorization and revalidation of the
// UID/DBID and current rank membership before submission. No unrelated group
// is removed. When the desired group already exists, preserve legacy behavior.
inline std::optional<RankChange> rank_change(const RankingClient& c,
    std::int64_t ticks,const Constants& conf) {
    if(!c.full||is_bot(c,conf)||!c.database_id.value||!c.uid.valid())return {};
    auto wanted=rank_group(ticks,conf);
    if(!wanted||has_group(c,*wanted))return {};
    RankChange result{*wanted,{}};
    for(auto g:c.groups) {
        if(std::any_of(conf.thresholds.begin(),conf.thresholds.end(),
            [&](const auto& t){return t.group==g;})&&
            std::find(result.remove.begin(),result.remove.end(),g)==result.remove.end())
            result.remove.push_back(g);
    }
    return result;
}
// Computes a staged update only. Persistence and notification acknowledgment
// belong to the serialized caller; no partial mutation on invalid tick data.
inline std::optional<TSUser> accrue_online_time(const TSUser& before,
    const RankingClient& c,std::size_t channel_users,std::int64_t now,const Constants& conf) {
    if(!c.full||is_bot(c,conf)||before.UserID!=c.uid||!c.id.value||
       now<0||now>max_datetime_ticks||before.LastUpdate<0||
       before.LastUpdate>max_datetime_ticks||before.OnlineTime<0||
       !std::isfinite(before.Score)||!std::isfinite(conf.score_per_tick)||
       conf.score_per_tick<0)return {};
    TSUser next=before;
    if(!c.name.empty())next.Name=c.name;
    next.ClientID=c.id;
    if(!next.RankingEnabled||c.channel==conf.afk_channel||c.channel==ChannelId{1}||
       has_group(c,conf.no_afk_group)||channel_users<2)return next;
    const auto delta=now-before.LastUpdate;
    if(delta>=0&&delta<=3*ticks_per_minute) {
        if(next.OnlineTime>std::numeric_limits<std::int64_t>::max()-delta)return {};
        next.OnlineTime+=delta;
        next.Score+=conf.score_per_tick;
        if(!std::isfinite(next.Score))return {};
    }
    next.LastUpdate=now;
    return next;
}
inline bool own_channel_notice_due(const TSUser& u,const Constants& conf) {
    const auto threshold=conf.time_to_allow_channel_creation.count();
    return u.RankingEnabled&&u.WantsOwnChannel&&u.ChannelID.value!=0&&
        !u.WantsOwnChannelNotificationSend&&threshold>=0&&
        threshold<=std::numeric_limits<std::int64_t>::max()/ticks_per_minute&&
        u.OnlineTime>=threshold*ticks_per_minute;
}
inline bool daily_notice_due(const TSUser& u,std::int64_t now,const Constants& conf) {
    if(!conf.send_daily_message||u.NotificationSend||now<0||now>max_datetime_ticks||
        u.LastNotification<0||u.LastNotification>max_datetime_ticks)return false;
    const auto diff=now-u.LastNotification;
    return diff>720*ticks_per_minute||diff< -720*ticks_per_minute;
}
} // namespace mssv::ranking
