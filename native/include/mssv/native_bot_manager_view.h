// TS3AudioBot contributors. Licensed under OSL-3.0.
// Profile launch selection over the existing generation-safe lifecycle.
#pragma once
#include "mssv/native_config_repository.h"
#include "mssv/native_bot_lifecycle.h"
namespace mssv {
struct NativeBotProfile {
    std::string name,address;std::shared_ptr<NativeConfigState> config;
};
// Config is privileged and may contain credentials. Never serialize this
// launch object as panel data. Existing lifecycle remains the sole bot owner.
inline std::optional<std::vector<NativeBotProfile>> native_autorun_profiles(NativeConfigRepository& repo){
    auto names=repo.all_bots();if(!names)return {};
    std::vector<NativeBotProfile> result;
    for(auto& name:*names){
        auto config=repo.get_bot(name);if(!config)continue;
        auto run=config->get("run"),addr=config->get("connect.address");
        if(!run||!addr)return {};
        auto enabled=std::get_if<bool>(&run->value);auto address=std::get_if<std::string>(&addr->value);
        if(!enabled||!address)return {};
        if(*enabled)result.push_back({name,*address,std::move(config)});
    }
    return result;
}
template<class Lifecycle>
class NativeBotManagerView {
    Lifecycle& lifecycle_;
public:
    using Time=typename Lifecycle::Time;
    explicit NativeBotManagerView(Lifecycle& life):lifecycle_(life){}
    auto by_id(std::size_t id)const{return lifecycle_.registry().by_id(id);}
    auto by_name(std::string_view name)const{return lifecycle_.registry().by_name(name);}
    auto list(Time now)const{return lifecycle_.registry().list(now);}
    std::size_t count()const noexcept{return lifecycle_.registry().size();}
    auto stop(ts::BotRegistration registration,Time now){return lifecycle_.erase(registration,now);}
    bool shutdown(){return lifecycle_.shutdown();}
};
}
