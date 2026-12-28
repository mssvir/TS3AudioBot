// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_system_data.h"
#include <map>
#include <string>
#include <limits>
#include <optional>
namespace mssv {
// Owner-local accounting only, no automatic network upload. All time
// arguments are monotonic milliseconds; persistence and UTC association
// belong to the service owner.
inline void stats_add(std::uint64_t& a,std::uint64_t b)noexcept{
    a+=std::min(b,std::numeric_limits<std::uint64_t>::max()-a);
}
struct NativeFactoryStats{
    std::uint64_t requests=0,successful=0,from_user=0,searches=0,play_ms=0;
};
struct NativeStatsPoint{
    std::uint32_t id=0,running_bots=0;
    std::uint64_t uptime_ms=0,bots_ms=0,commands=0,from_user=0,from_api=0;
    std::map<std::string,NativeFactoryStats,std::less<>> factories;
};
class NativeUsageStats {
    struct Running {std::string factory;std::uint64_t last;};
    std::map<std::uint64_t,Running> running_;
    NativeStatsPoint current_;
    std::uint64_t last_sample_,last_event_;
    std::uint32_t index_=0;
    static constexpr std::size_t max_factories=128,max_bots=4096;
    NativeFactoryStats* factory(std::string_view name){
        if(name.size()>128)return nullptr;
        auto it=current_.factories.find(name);
        if(it!=current_.factories.end())return &it->second;
        if(current_.factories.size()>=max_factories)return nullptr;
        return &current_.factories.try_emplace(std::string(name)).first->second;
    }
    bool observe(std::uint64_t now)noexcept{
        if(now<last_event_)return false;last_event_=now;return true;
    }
    bool account(Running& r,std::uint64_t now){
        auto* f=factory(r.factory);if(!f)return false;
        stats_add(f->play_ms,now-r.last);r.last=now;return true;
    }
public:
    explicit NativeUsageStats(std::uint64_t now=0):last_sample_(now),last_event_(now){}
    bool song_load(std::string_view name,bool success,bool user){
        auto* f=factory(name);if(!f)return false;
        stats_add(f->requests,1);if(success)stats_add(f->successful,1);if(user)stats_add(f->from_user,1);return true;
    }
    bool search(std::string_view name){auto* f=factory(name);if(!f)return false;stats_add(f->searches,1);return true;}
    void command(bool user,bool api)noexcept{
        stats_add(current_.commands,1);if(user)stats_add(current_.from_user,1);if(api)stats_add(current_.from_api,1);
    }
    bool start(std::uint64_t bot,std::string_view name,std::uint64_t now){
        if(!observe(now)||!factory(name))return false;
        auto i=running_.find(bot);
        if(i==running_.end()){
            if(running_.size()>=max_bots)return false;
            running_.emplace(bot,Running{std::string(name),now});
        }else{
            if(!account(i->second,now))return false;
            i->second={std::string(name),now};
        }
        return true;
    }
    bool stop(std::uint64_t bot,std::uint64_t now){
        if(!observe(now))return false;
        auto i=running_.find(bot);if(i==running_.end()||!account(i->second,now))return false;
        running_.erase(i);return true;
    }
    std::optional<NativeStatsPoint> sample(std::uint64_t now,std::uint32_t bots){
        if(now<last_event_||bots>max_bots)return {};
        // Reserve factory rows in the next interval before mutating counters.
        NativeStatsPoint next;
        for(auto& [id,r]:running_){
            if(!factory(r.factory))return {};
            next.factories.try_emplace(r.factory);
        }
        auto elapsed=now-last_sample_;
        if(bots&&elapsed>std::numeric_limits<std::uint64_t>::max()/bots)return {};
        for(auto& [id,r]:running_)if(!account(r,now))return {};
        last_event_=last_sample_=now;
        current_.uptime_ms=elapsed;current_.bots_ms=elapsed*bots;current_.running_bots=bots;
        index_=(index_+1)%10080;current_.id=index_+1;
        auto result=std::move(current_);current_=std::move(next);return result;
    }
};
}
