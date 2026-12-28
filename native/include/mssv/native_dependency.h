// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Port of Dependency/*.cs. Licensed under OSL-3.0.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <typeindex>
#include <type_traits>
#include <utility>
#include <vector>
namespace mssv {
// All keys are exact native service types. Explicit factories replace
// constructor and private-property reflection. Never use as a rights check.
class NativeInjector {
public:
    using Key=std::type_index;
    using Object=std::shared_ptr<void>;
    using Map=std::map<Key,Object>;
    explicit NativeInjector(std::shared_ptr<const NativeInjector> parent={},bool null_object=false)
        :parent_(std::move(parent)),null_(null_object){}
    [[nodiscard]] Object get(Key key)const{
        if(null_)return {};
        if(auto it=objects_.find(key);it!=objects_.end())return it->second;
        if(hidden_.contains(key)||!parent_)return {};
        return parent_->get(key);
    }
    template<class T>[[nodiscard]] std::shared_ptr<T> get()const{
        return std::static_pointer_cast<T>(get(typeid(T)));
    }
    template<class T>[[nodiscard]] std::shared_ptr<T> require()const{
        auto value=get<T>();if(!value)throw std::runtime_error("native service not available");return value;
    }
    template<class T>bool add(std::shared_ptr<T> value){
        if(null_||!value)return false;
        objects_.insert_or_assign(typeid(T),std::move(value));
        return true;
    }
    template<class Service,class Impl>bool add_as(std::shared_ptr<Impl> value){
        static_assert(std::is_convertible_v<Impl*,Service*>);
        return add<Service>(std::static_pointer_cast<Service>(std::move(value)));
    }
    template<class T>void hide_parent(){hidden_.insert(typeid(T));}
    void clear_hidden()noexcept{hidden_.clear();}
    [[nodiscard]] const Map& local_modules()const noexcept{return objects_;}
    [[nodiscard]] static std::shared_ptr<const NativeInjector> null_injector(){
        static auto instance=std::make_shared<const NativeInjector>(nullptr,true);return instance;
    }
private:
    std::shared_ptr<const NativeInjector> parent_;
    Map objects_;
    std::set<Key> hidden_;
    bool null_=false;
    friend class NativeDependencyBuilder;
};
enum class NativeDependencyStatus { ready,duplicate,missing_or_cycle,factory_failed,capacity };
class NativeDependencyBuilder {
    using Key=NativeInjector::Key;
    struct Module{
        Key service;
        std::vector<Key> dependencies;
        std::function<bool(NativeInjector&)> create;
    };
    std::vector<Module> requests_;
    std::set<Key> services_;
public:
    static constexpr std::size_t max_modules=1024;
    template<class Service,class Impl=Service,class... Dependencies>
    [[nodiscard]] NativeDependencyStatus request(){
        static_assert(std::is_convertible_v<Impl*,Service*>);
        if(requests_.size()>=max_modules)return NativeDependencyStatus::capacity;
        Key service=typeid(Service);
        if(services_.contains(service))return NativeDependencyStatus::duplicate;
        Module m{service,{Key(typeid(Dependencies))...},[](NativeInjector& staged){
            if(auto existing=staged.get<Impl>())return staged.add_as<Service>(std::move(existing));
            auto instance=std::make_shared<Impl>(staged.require<Dependencies>()...);
            return staged.add_as<Service>(std::move(instance));
        }};
        requests_.push_back(std::move(m));services_.insert(service);return NativeDependencyStatus::ready;
    }
    // Construction and publication are separated. A failed graph never
    // publishes partial module registrations. Factories must be RAII-safe
    // and must defer irreversible startup until the graph is committed.
    [[nodiscard]] NativeDependencyStatus build(NativeInjector& target){
        if(target.null_)return NativeDependencyStatus::factory_failed;
        try{
            NativeInjector staged=target;
            std::vector<bool> built(requests_.size(),false);std::size_t remaining=requests_.size();
            while(remaining){
                bool progress=false;
                for(std::size_t i=0;i<requests_.size();++i){
                    if(built[i])continue;
                    const auto& m=requests_[i];bool ready=true;
                    for(auto key:m.dependencies)if(!staged.get(key)){ready=false;break;}
                    if(!ready)continue;
                    if(!m.create(staged))return NativeDependencyStatus::factory_failed;
                    built[i]=true;--remaining;progress=true;
                }
                if(!progress)return NativeDependencyStatus::missing_or_cycle;
            }
            target.objects_.swap(staged.objects_);
            requests_.clear();services_.clear();return NativeDependencyStatus::ready;
        }catch(...){return NativeDependencyStatus::factory_failed;}
    }
};
} // namespace mssv
