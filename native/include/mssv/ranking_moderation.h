// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Legacy moderation logic; results are candidates only. The authenticated
// owner must check epoch, client identity, explicit configuration and rights.
#pragma once
#include "mssv/ranking_policy.h"
#include <deque>
namespace mssv::ranking {
class BadUsernameRules {
    struct Rule {std::string value;bool substring;};
    std::vector<Rule> rules_;
    bool ignore_case_=true;
    static std::string fold(std::string_view value,bool ignore_case) {
        std::string out(value);
        if(ignore_case)for(auto& c:out)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
        return out;
    }
public:
    // Reject empty wildcard patterns (legacy "*" matched everyone).
    // Only ASCII-insensitive matching is implemented; Unicode case folding
    // must be provided before enabling this policy for non-ASCII names.
    bool load(std::string_view file,bool ignore_case=true) {
        if(file.size()>256*1024)return false;
        if(file.starts_with("\xef\xbb\xbf"))file.remove_prefix(3);
        std::vector<Rule> staged;
        while(!file.empty()) {
            auto pos=file.find('\n');
            auto line=file.substr(0,pos);
            if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
            if(line.size()>512||!native_utf8_to_utf16(line))return false;
            if(!line.empty()) {
                auto value=fold(line,ignore_case);
                const bool wildcard=value.find('*')!=std::string::npos;
                if(ignore_case&&std::any_of(value.begin(),value.end(),[](unsigned char c){return c>=128;}))
                    return false;
                if(wildcard)std::erase(value,'*');
                if(value.empty()||staged.size()>=2048)return false;
                staged.push_back({std::move(value),wildcard});
            }
            if(pos==std::string_view::npos)break;
            file.remove_prefix(pos+1);
        }
        rules_=std::move(staged);
        ignore_case_=ignore_case;
        return true;
    }
    bool matches(std::string_view name)const {
        if(name.empty()||name.size()>512||!native_utf8_to_utf16(name))return false;
        if(ignore_case_&&std::any_of(name.begin(),name.end(),[](unsigned char c){return c>=128;}))
            return false;
        auto value=fold(name,ignore_case_);
        for(const auto& rule:rules_) {
            if(rule.substring?value.find(rule.value)!=std::string::npos:value==rule.value)return true;
        }
        return false;
    }
    std::optional<std::vector<ClientId>> candidates(std::span<const RankingClient> rows)const {
        if(!valid_ranking_snapshot(rows))return {};
        std::vector<ClientId> result;
        for(const auto& c:rows)if(c.full&&matches(c.name))result.push_back(c.id);
        return result;
    }
};

enum class MoveRate { allowed, alert, invalid, capacity };
class MoveRateMonitor {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    std::map<ClientId,std::pair<Uid,std::deque<Time>>> entries_;
    std::optional<Time> last_;
public:
    void reset(){entries_.clear();last_.reset();}
    void disconnect(ClientId id){entries_.erase(id);}
    MoveRate moved(ClientId id,const Uid& uid,Time now) {
        if(!id.value||!uid.valid()||(last_&&now<*last_))return MoveRate::invalid;
        last_=now;
        auto existing=entries_.find(id);
        if(existing==entries_.end()) {
            if(entries_.size()>=ranking_max_clients)return MoveRate::capacity;
            existing=entries_.emplace(id,std::pair{uid,std::deque<Time>{}}).first;
        }
        auto& [identity,times]=existing->second;
        if(identity!=uid){identity=uid;times.clear();}
        while(!times.empty()&&now-times.front()>std::chrono::seconds{5})times.pop_front();
        if(times.size()>=3)return MoveRate::alert;
        times.push_back(now);
        return MoveRate::allowed;
    }
};
inline std::optional<std::vector<ClientId>> admin_recipients(
    std::span<const RankingClient> rows,const Constants& conf) {
    if(!conf.admin_group.value||!valid_ranking_snapshot(rows))return {};
    std::vector<ClientId> result;
    for(const auto& c:rows)if(c.full&&has_group(c,conf.admin_group))result.push_back(c.id);
    return result;
}
enum class AdminEvent { server_edited, group_added, group_removed };
inline std::optional<std::string> admin_event_message(const RankingClient& actor,
    AdminEvent event,ServerGroupId group,std::string_view target,const Constants& conf) {
    if(!actor.full||is_bot(actor,conf)||actor.name.size()>512||
       target.size()>512||!native_utf8_to_utf16(actor.name)||!native_utf8_to_utf16(target))return {};
    if(event==AdminEvent::server_edited)return actor.name+" has modified the server!";
    if(!group.value)return {};
    if(event==AdminEvent::group_added)return actor.name+" has added Server Group "+group.text()+" to "+std::string(target);
    if(event==AdminEvent::group_removed)return actor.name+" has removed Server Group "+group.text()+" from "+std::string(target);
    return {};
}
struct LegacyAfkDecision {
    ClientId client;
    Uid uid;
    ChannelId destination;
    bool warn=false,move=false;
};
inline std::optional<std::vector<LegacyAfkDecision>> legacy_afk_plan(
    std::span<const RankingClient> rows,ChannelId afk,ServerGroupId bot,ServerGroupId excluded,
    std::chrono::minutes limit=std::chrono::minutes{60}) {
    if(!afk.value||!bot.value||!excluded.value||limit.count()<1||
       !valid_ranking_snapshot(rows))return {};
    std::map<ChannelId,std::size_t> counts;
    for(const auto& c:rows)if(!has_group(c,bot))++counts[c.channel];
    std::vector<LegacyAfkDecision> result;
    for(const auto& c:rows) {
        if(!c.full||!c.idle||c.channel==afk||counts[c.channel]<=1||
           has_group(c,bot)||has_group(c,excluded))continue;
        auto minutes=rounded_idle_minutes(*c.idle);
        if(minutes>=limit.count()-1)result.push_back({c.id,c.uid,afk,true,minutes>=limit.count()});
    }
    return result;
}
} // namespace mssv::ranking
