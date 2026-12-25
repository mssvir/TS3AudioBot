// TS3AudioBot contributors. Licensed under OSL-3.0.
// Core startup/shutdown sequencing for explicitly owned native modules.
#pragma once
#include <array>
#include <functional>
#include <cstddef>
namespace mssv {
enum class NativeCoreModule:std::size_t {config,monitor,database,plugins,web,rights,bots,tokens,commands,resolver,stats,count};
enum class NativeCoreStep {done,pending,failed};
class NativeCoreLifecycle {
public:
    enum class State {idle,starting,running,stopping,stopped,failed};
    struct Module {
        std::function<NativeCoreStep()> start,stop;
    };
private:
    static constexpr std::size_t n=static_cast<std::size_t>(NativeCoreModule::count);
    static constexpr std::array start_order{NativeCoreModule::config,NativeCoreModule::monitor,NativeCoreModule::database,
        NativeCoreModule::plugins,NativeCoreModule::rights,NativeCoreModule::tokens,NativeCoreModule::commands,
        NativeCoreModule::resolver,NativeCoreModule::web,NativeCoreModule::stats,NativeCoreModule::bots};
    static constexpr std::array stop_order{NativeCoreModule::bots,NativeCoreModule::stats,NativeCoreModule::plugins,
        NativeCoreModule::web,NativeCoreModule::commands,NativeCoreModule::tokens,NativeCoreModule::rights,
        NativeCoreModule::database,NativeCoreModule::resolver,NativeCoreModule::monitor,NativeCoreModule::config};
    std::array<Module,n> modules_{};
    std::array<bool,n> touched_{};
    std::size_t cursor_=0;
    State state_=State::idle;
    bool failed_=false,interrupt_=false;
    static std::size_t index(NativeCoreModule m)noexcept{return static_cast<std::size_t>(m);}
    static NativeCoreStep call(const std::function<NativeCoreStep()>& f)noexcept{
        if(!f)return NativeCoreStep::failed;try{return f();}catch(...){return NativeCoreStep::failed;}
    }
public:
    State state()const noexcept{return state_;}
    bool install(NativeCoreModule m,Module module){
        auto i=index(m);if(state_!=State::idle||i>=n||!module.start||!module.stop||modules_[i].start)return false;
        modules_[i]=std::move(module);return true;
    }
    bool start()noexcept{
        if(state_!=State::idle)return false;
        for(auto& m:modules_)if(!m.start||!m.stop)return false;
        cursor_=0;state_=State::starting;return true;
    }
    void stop()noexcept{
        if(state_==State::running||state_==State::starting){state_=State::stopping;cursor_=0;}
    }
    // Return true only on the second interrupt; caller owns process exit.
    bool interrupt()noexcept{if(interrupt_)return true;interrupt_=true;stop();return false;}
    State poll()noexcept{
        if(state_==State::starting){
            auto i=index(start_order[cursor_]);touched_[i]=true;
            auto r=call(modules_[i].start);
            if(r==NativeCoreStep::failed){failed_=true;stop();}
            else if(r==NativeCoreStep::done&&++cursor_==n)state_=State::running;
        }else if(state_==State::stopping){
            while(cursor_<n&&!touched_[index(stop_order[cursor_])])++cursor_;
            if(cursor_==n){state_=failed_?State::failed:State::stopped;return state_;}
            auto i=index(stop_order[cursor_]);auto r=call(modules_[i].stop);
            if(r==NativeCoreStep::failed){failed_=true;return state_;} // retain custody; explicit retry
            if(r==NativeCoreStep::done){touched_[i]=false;++cursor_;}
        }
        return state_;
    }
};
}
