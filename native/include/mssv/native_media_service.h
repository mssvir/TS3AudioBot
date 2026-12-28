// Licensed under OSL-3.0. Serialized resolver completion routing.
// One service-wide pool, explicit unique bot lifetime routes. No additional
// thread, socket or poll loop. Manager/store and callback dependencies must
// outlive their registered owner; remove before destroying a bot.
#pragma once
#include "mssv/native_media_command_owner.h"
namespace mssv {
template<class Jobs=NativeResolverJobs<>,std::size_t MaxBots=128>
class NativeMediaService {
    static_assert(MaxBots>0&&MaxBots<=256);
public:
    using Owner=NativeMediaCommandOwner<Jobs>;
    using Report=typename Owner::Report;
    using Completion=typename Owner::Completion;
private:
    Jobs& jobs_;
    std::map<std::uint64_t,std::unique_ptr<Owner>> owners_;
    std::uint64_t serial_=0,last_pump_=0;
    bool closed_=false;
public:
    explicit NativeMediaService(Jobs& jobs):jobs_(jobs){}
    NativeMediaService(const NativeMediaService&)=delete;
    NativeMediaService& operator=(const NativeMediaService&)=delete;
    ~NativeMediaService(){retire_all();}
    [[nodiscard]] int fd()const noexcept{return jobs_.fd();}
    [[nodiscard]] bool cleanup_failed()const noexcept{return jobs_.cleanup_failed();}
    [[nodiscard]] std::optional<std::uint64_t> add(NativePlayManager& play,NativePlaylistStore& store,
        typename Owner::Admit admit,typename Owner::Reauthorize rights,std::function<bool()> resume={}){
        if(closed_||owners_.size()>=MaxBots||serial_==UINT64_MAX||!admit||!rights)return {};
        auto id=++serial_;
        owners_.emplace(id,std::make_unique<Owner>(jobs_,play,store,id,std::move(admit),std::move(rights),std::move(resume)));
        return id;
    }
    [[nodiscard]] Owner* find(std::uint64_t route)noexcept{
        auto it=owners_.find(route);return it==owners_.end()?nullptr:it->second.get();
    }
    // Caller must first retire the route's dispatcher (handlers borrow
    // this owner), and then remove it before releasing manager/store.
    [[nodiscard]] bool remove(std::uint64_t route){return owners_.erase(route)!=0;}
    void retire_all(){closed_=true;owners_.clear();}
    // Collect all currently available completions after draining eventfd.
    // Unknown or retired routes cannot mutate another bot, but global
    // cleanup diagnostics must still be reported. No callback in worker.
    template<class Receive>bool drain(Receive&& receive){
        if(!jobs_.drain_wake())return false;
        while(auto result=jobs_.take()){
            if(auto* owner=find(result->route))receive(owner->apply_report(std::move(*result)));
            else{
                Report report;report.route=result->route;report.token=result->token;
                report.status=result->cleanup_failed?Completion::cleanup_failed:Completion::stale;
                receive(std::move(report));
            }
        }
        return true;
    }
    // Owner runs this after current transport policy and completions.
    // Rotate the starting bot so capacity pressure does not always favor
    // the smallest route. Limit work per iteration without extra threads.
    [[nodiscard]] std::size_t pump(std::size_t budget){
        if(closed_||!budget||owners_.empty()||jobs_.cleanup_failed())return 0;
        auto it=owners_.upper_bound(last_pump_);
        std::size_t count=0;
        for(std::size_t i=0;i<owners_.size()&&count<budget;++i){
            if(it==owners_.end())it=owners_.begin();
            last_pump_=it->first;
            if(it->second->pump())++count;
            ++it;
        }
        return count;
    }
};
}
