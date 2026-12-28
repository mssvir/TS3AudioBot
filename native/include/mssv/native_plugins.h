// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_command_binding.h"
#include <algorithm>
#include <charconv>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace mssv {
enum class NativePluginStatus {off,ready,active,disabled,error,not_available};
enum class NativePluginResponse {ok,crash,missing_dependency,missing_context,invalid_binary,no_type_match,
    too_many_plugins,unknown_error,plugin_not_found,compile_error,disabled,not_supported};
enum class NativePluginType {none,bot_plugin,core_plugin,factory,commands};
struct NativePluginMeta {std::string name,description,author,project_url,version;};
inline std::string native_plugin_logger_name(std::string_view type){
    return "TS3AudioBot.Plugins."+std::string(type.empty()?"Unknown":type);
}
class NativeTabPlugin {
public:
    virtual ~NativeTabPlugin()=default;
    virtual NativePluginResponse initialize()=0;
    // Must be safe after a failed initialize. Owner stops all callbacks
    // and removes command publications before calling shutdown.
    virtual void shutdown()noexcept=0;
    virtual NativeCommandBag commands()=0;
};
class NativeCorePlugin:public NativeTabPlugin {};
class NativeBotPlugin:public NativeTabPlugin {};
struct NativePluginStatusInfo {
    std::size_t id;std::string name;NativePluginStatus status;NativePluginType type;
};
inline std::string native_plugin_overview(std::span<const NativePluginStatusInfo> rows){
    if(rows.empty())return "No plugins found!";
    std::string out="All available plugins:\n";
    auto digits=std::to_string(rows.size()).size();
    constexpr std::string_view labels[]={"OFF","RDY","+ON","UNL","ERR","N/A"};
    for(auto& row:rows){
        auto n=std::to_string(row.id);
        out+="#";if(n.size()<digits)out.append(digits-n.size(),'0');out+=n;out+="|";
        auto status=static_cast<std::size_t>(row.status);out+=status<6?labels[status]:"ERR";
        out+="|";out+=row.name.empty()?"<not loaded>":row.name;out+="\n";
    }
    return out;
}
// Static/linked C++ plugin registry, no CLR, discovery by reflection or
// loading untrusted shared objects. Publication must be transactional:
// false leaves the existing dispatcher unchanged. remove must synchronously
// revoke every handler and quiesce in-flight calls before returning true.
// Registry and publication owner have a common serialized lifetime.
class NativePluginManager {
public:
    using Context=std::uint64_t; // full bot registration generation, 0=core
    using Factory=std::function<std::unique_ptr<NativeTabPlugin>(Context)>;
    using Publish=std::function<bool(std::size_t,Context,const NativeCommandBag&)>;
    using Remove=std::function<bool(std::size_t,Context)>;
    static constexpr std::size_t max_plugins=256,max_instances=4096;
private:
    struct Instance {std::unique_ptr<NativeTabPlugin> plugin;NativeCommandBag bag;};
    struct Entry {
        std::size_t id;std::string key;NativePluginMeta meta;NativePluginType type;
        Factory factory;NativePluginStatus status=NativePluginStatus::ready;
        std::map<Context,Instance> instances{};
    };
    std::vector<Entry> entries_;
    Publish publish_;Remove remove_;
    std::size_t active_=0;
    Entry* find(std::string_view id){
        for(auto& e:entries_)if(e.key==id)return &e;
        std::size_t number=0;
        auto r=std::from_chars(id.data(),id.data()+id.size(),number);
        if(!id.empty()&&r.ec==std::errc{}&&r.ptr==id.data()+id.size()){
            for(auto& e:entries_)if(e.id==number)return &e;
            return nullptr;
        }
        for(auto& e:entries_)if(e.meta.name==id)return &e;
        return nullptr;
    }
    NativePluginResponse stop_instance(Entry& e,Context context){
        auto i=e.instances.find(context);if(i==e.instances.end())return NativePluginResponse::ok;
        if(!remove_||!remove_(e.id,context))return NativePluginResponse::unknown_error;
        i->second.plugin->shutdown();e.instances.erase(i);--active_;return NativePluginResponse::ok;
    }
public:
    NativePluginManager(Publish publish,Remove remove):publish_(std::move(publish)),remove_(std::move(remove)){}
    NativePluginManager(const NativePluginManager&)=delete;
    NativePluginManager& operator=(const NativePluginManager&)=delete;
    // Mandatory explicit shutdown before destruction; failed revocation
    // cannot safely destroy live handlers. Owner must keep this registry.
    ~NativePluginManager(){if(active_)std::terminate();}
    bool add(std::string key,NativePluginMeta meta,NativePluginType type,Factory factory){
        if(key.empty()||key.size()>256||!factory||entries_.size()>=max_plugins||
            (type!=NativePluginType::core_plugin&&type!=NativePluginType::bot_plugin&&type!=NativePluginType::commands))return false;
        for(auto& e:entries_)if(e.key==key||(!meta.name.empty()&&e.meta.name==meta.name))return false;
        std::size_t id=0;
        while(std::any_of(entries_.begin(),entries_.end(),[&](auto& e){return e.id==id;}))++id;
        entries_.push_back({id,std::move(key),std::move(meta),type,std::move(factory)});return true;
    }
    NativePluginResponse start(std::string_view id,Context context=0){
        auto* e=find(id);if(!e)return NativePluginResponse::plugin_not_found;
        if(e->status==NativePluginStatus::disabled)return NativePluginResponse::disabled;
        if(e->type==NativePluginType::bot_plugin&&!context)return NativePluginResponse::missing_context;
        if(e->type!=NativePluginType::bot_plugin)context=0;
        if(e->instances.contains(context))return NativePluginResponse::ok;
        if(active_>=max_instances)return NativePluginResponse::too_many_plugins;
        if(!publish_||!remove_)return NativePluginResponse::missing_dependency;
        auto [i,added]=e->instances.try_emplace(context);
        if(!added)return NativePluginResponse::unknown_error;
        auto fail=[&](NativePluginResponse reason){
            if(i->second.plugin)i->second.plugin->shutdown();
            e->instances.erase(i);e->status=NativePluginStatus::error;return reason;
        };
        try{
            auto& obj=i->second;
            obj.plugin=e->factory(context);if(!obj.plugin)return fail(NativePluginResponse::missing_dependency);
            auto result=obj.plugin->initialize();if(result!=NativePluginResponse::ok)return fail(result);
            obj.bag=obj.plugin->commands();
            if(!publish_(e->id,context,obj.bag))return fail(NativePluginResponse::unknown_error);
        }catch(...){return fail(NativePluginResponse::crash);}
        ++active_;e->status=NativePluginStatus::active;return NativePluginResponse::ok;
    }
    NativePluginResponse stop(std::string_view id,Context context=0){
        auto* e=find(id);if(!e)return NativePluginResponse::plugin_not_found;
        if(e->type!=NativePluginType::bot_plugin)context=0;
        if(context||e->type!=NativePluginType::bot_plugin){
            auto r=stop_instance(*e,context);if(r!=NativePluginResponse::ok)return r;
        }else while(!e->instances.empty()){
            auto r=stop_instance(*e,e->instances.begin()->first);if(r!=NativePluginResponse::ok)return r;
        }
        if(e->instances.empty()&&e->status!=NativePluginStatus::disabled)e->status=NativePluginStatus::ready;
        return NativePluginResponse::ok;
    }
    bool disable(std::string_view id){
        auto* e=find(id);if(!e||stop(id)!=NativePluginResponse::ok)return false;
        e->status=NativePluginStatus::disabled;return true;
    }
    bool enable(std::string_view id){
        auto* e=find(id);if(!e||e->status!=NativePluginStatus::disabled)return false;
        e->status=NativePluginStatus::ready;return true;
    }
    bool stop_bot(Context context){
        if(!context)return false;
        bool ok=true;
        for(auto& e:entries_)if(e.type==NativePluginType::bot_plugin){
            if(stop_instance(e,context)!=NativePluginResponse::ok)ok=false;
            else if(e.instances.empty()&&e.status==NativePluginStatus::active)e.status=NativePluginStatus::ready;
        }
        return ok;
    }
    bool shutdown(){
        bool ok=true;
        for(auto& e:entries_)if(stop(e.key)!=NativePluginResponse::ok)ok=false;
        return ok;
    }
    std::vector<NativePluginStatusInfo> overview(Context context=0)const{
        std::vector<NativePluginStatusInfo> out;out.reserve(entries_.size());
        for(auto& e:entries_){
            auto status=e.status;
            if(e.type==NativePluginType::bot_plugin&&status!=NativePluginStatus::disabled){
                if(!context)status=NativePluginStatus::not_available;
                else if(e.instances.contains(context))status=NativePluginStatus::active;
                else if(status==NativePluginStatus::active)status=NativePluginStatus::ready;
            }
            out.push_back({e.id,e.meta.name,status,e.type});
        }
        return out;
    }
};
}
