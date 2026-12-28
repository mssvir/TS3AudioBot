// KBTS3AudioBot contributors. Licensed under OSL-3.0.
// Shared online counter for both legacy plugins. State is serialized by the
// plugin owner, with persistence on its existing worker. No timer/thread,
// file opening, or channel edit is performed implicitly.
#pragma once
#include "mssv/ranking_policy.h"
namespace mssv::ranking {
struct CounterDisplay {std::string name,description,topic;};
class OnlineCounter {
    std::vector<std::pair<std::string,std::string>> users_;
    std::set<std::string,std::less<>> seen_;
    std::size_t count_=0;
public:
    std::size_t current()const noexcept{return count_;}
    std::size_t today()const noexcept{return users_.size();}
    // Both old files store matching parallel arrays. Reject duplicate IDs,
    // missing pairs and over-limit imports without modifying current state.
    bool load(std::string_view json) {
        auto root=NativeJsonParser::parse(json);
        if(!root)return false;
        auto ids=root->member("UserIds"),names=root->member("UserNames");
        if(!ids||!names)return false;
        auto a=std::get_if<NativeJson::Array>(&ids->value);
        auto b=std::get_if<NativeJson::Array>(&names->value);
        if(!a||!b||a->size()!=b->size()||a->size()>ranking_max_daily_users)return false;
        OnlineCounter staged;
        for(std::size_t i=0;i<a->size();++i) {
            auto id=std::get_if<std::string>(&(*a)[i].value);
            auto name=std::get_if<std::string>(&(*b)[i].value);
            if(!id||!name||!Uid{*id}.valid()||name->size()>512||
               !staged.seen_.insert(*id).second)return false;
            staged.users_.emplace_back(*id,*name);
        }
        staged.count_=count_;
        *this=std::move(staged);
        return true;
    }
    std::optional<std::string> save()const {
        NativeJson::Array ids,names;
        ids.reserve(users_.size());
        names.reserve(users_.size());
        for(const auto& [id,name]:users_) {
            ids.push_back(NativeJson{id});
            names.push_back(NativeJson{name});
        }
        return NativeJsonWriter::serialize(NativeJson{NativeJson::Object{
            {"UserIds",NativeJson{std::move(ids)}},{"UserNames",NativeJson{std::move(names)}}}});
    }
    // Return a staged result so an owner can persist before publishing it.
    std::optional<OnlineCounter> observe(std::span<const RankingClient> rows,
        const Constants& conf,bool connected,bool reset=false)const {
        if(!valid_ranking_snapshot(rows))return {};
        OnlineCounter next=reset?OnlineCounter{}:*this;
        next.count_=0;
        for(const auto& c:rows) {
            if(!c.full||is_bot(c,conf))continue;
            ++next.count_;
            if(!(connected||reset)||next.seen_.contains(c.uid.value))continue;
            if(next.users_.size()>=ranking_max_daily_users)return {};
            next.seen_.insert(c.uid.value);
            next.users_.emplace_back(c.uid.value,c.name);
        }
        // Serialization cap also bounds the subsequent disk write.
        if(!next.save())return {};
        return next;
    }
    // Caller supplies the original-format wall time in the configured locale.
    // Reject oversized descriptions rather than silently truncating history.
    std::optional<CounterDisplay> display(std::string_view last_reset,
        std::size_t max_description=8192)const {
        if(last_reset.size()>128||!native_utf8_to_utf16(last_reset))return {};
        CounterDisplay out{"[cspacer73]Today "+std::to_string(count_)+" of "+
            std::to_string(users_.size())+" online",{}, "Last Reset: "+std::string(last_reset)};
        out.description=out.topic+"\n\n[b]Userlist:[/b]\n";
        if(users_.empty())out.description+="No user Online";
        for(const auto& [id,name]:users_) {
            (void)id;
            if(out.description.size()>max_description||
                name.size()+3>max_description-out.description.size())return {};
            out.description+="- "+name+"\n";
        }
        if(out.description.size()>max_description)return {};
        return out;
    }
};
inline bool counter_reset_due(std::int64_t local_day,std::int64_t last_reset_day,
    std::chrono::minutes minute_of_day,const Constants& conf) {
    const auto now=minute_of_day.count();
    if(conf.reset_time.count()<0||conf.reset_time.count()>23)return false;
    const auto reset=conf.reset_time.count()*60;
    return local_day>=0&&local_day>last_reset_day&&now>=0&&now<1440&&
        now>=reset&&now<reset+2;
}
// Legacy statistics JSON array, one entry per successful poll after the
// initial skipped poll. Timestamp is a trusted UTC ISO string from owner.
class CounterStatistics {
    bool first_=true;
public:
    bool should_sample(bool checking) {
        if(first_){first_=false;return false;}
        return !checking;
    }
    static std::optional<std::string> append(std::string_view existing,
        std::string_view utc_timestamp,std::uint32_t count) {
        if(utc_timestamp.empty()||utc_timestamp.size()>64||
           !native_utf8_to_utf16(utc_timestamp))return {};
        NativeJson::Array rows;
        if(!existing.empty()) {
            auto root=NativeJsonParser::parse(existing);
            if(!root)return {};
            auto a=std::get_if<NativeJson::Array>(&root->value);
            if(!a)return {};
            rows=std::move(*a);
        }
        if(rows.size()>=16000)return {};
        for(const auto& row:rows) {
            const auto stamp=row.member("Timestamp"),number=row.member("UserCount");
            if(!stamp||!number)return {};
            auto s=std::get_if<std::string>(&stamp->value);
            auto n=std::get_if<std::int64_t>(&number->value);
            if(!s||s->empty()||s->size()>64||!n||*n<0||
               *n>std::numeric_limits<std::uint32_t>::max())return {};
        }
        rows.push_back(NativeJson{NativeJson::Object{
            {"Timestamp",NativeJson{std::string(utc_timestamp)}},
            {"UserCount",NativeJson{static_cast<std::uint64_t>(count)}}}});
        return NativeJsonWriter::serialize(NativeJson{std::move(rows)});
    }
};
} // namespace mssv::ranking
