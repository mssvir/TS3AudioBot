// TSLib contributors. Licensed under OSL-3.0.
// Owner-polled replacement for DedicatedTaskScheduler/TickWorker.
// No dedicated thread per bot. The existing reactor owns wake and time.
#pragma once
#include "mssv/ts_helper_values.h"
#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
namespace mssv::ts {
inline constexpr std::string_view dispatcher_title="TS Dispatcher";
inline std::string create_log_thread_name(std::string_view name,LogId id){
    std::string result(name);if(id!=LogId::null())result+="["+id.text()+"]";return result;
}
inline std::string create_dispatcher_title(LogId id){return create_log_thread_name(dispatcher_title,id);}
class NativeOwnerScheduler {
public:
    using Task=std::function<void()>;
    using Wake=std::function<void()>;
    struct TimerId{std::size_t slot;std::uint64_t generation;bool operator==(const TimerId&)const=default;};
    struct Poll{std::size_t tasks=0,timers=0,errors=0;std::optional<std::uint64_t> deadline;bool drained=false;};
    static constexpr std::size_t task_capacity=1024,timer_capacity=128;
private:
    struct Timer{
        Task task;std::uint64_t generation=0,interval=0,due=0;bool enabled=false;
    };
    std::thread::id owner_=std::this_thread::get_id();
    std::mutex lock_;
    std::deque<Task> queue_;
    std::array<Timer,timer_capacity> timers_{};
    Wake wake_;
    std::uint64_t last_=0;
    bool closed_=false,dispatching_=false;
    bool owner()const noexcept{return std::this_thread::get_id()==owner_;}
    bool time(std::uint64_t now)noexcept{if(now<last_)return false;last_=now;return true;}
    static std::optional<std::uint64_t> due(std::uint64_t now,std::uint64_t interval)noexcept{
        if(!interval||interval>std::numeric_limits<std::uint64_t>::max()-now)return {};return now+interval;
    }
    Timer* timer(TimerId id)noexcept{
        if(id.slot>=timers_.size())return nullptr;
        auto& t=timers_[id.slot];return t.task&&t.generation==id.generation?&t:nullptr;
    }
    void wake()noexcept{try{if(wake_)wake_();}catch(...){}}
public:
    explicit NativeOwnerScheduler(Wake wake={}):wake_(std::move(wake)){}
    NativeOwnerScheduler(const NativeOwnerScheduler&)=delete;
    NativeOwnerScheduler& operator=(const NativeOwnerScheduler&)=delete;
    bool own_thread()const noexcept{return owner();}
    // Worker completion may post from another thread; accepted tasks are
    // retained until owner polls or explicitly closes with cancellation.
    bool post(Task task){
        if(!task)return false;
        {std::lock_guard guard(lock_);if(closed_||queue_.size()>=task_capacity)return false;queue_.push_back(std::move(task));}
        wake();return true;
    }
    std::optional<TimerId> create_timer(Task task,std::uint64_t interval,bool enabled,std::uint64_t now){
        if(!owner()||closed_||!task||!interval||!time(now))return {};
        auto d=due(now,interval);if(!d)return {};
        for(std::size_t i=0;i<timers_.size();++i){
            auto& t=timers_[i];if(t.task||t.generation==std::numeric_limits<std::uint64_t>::max())continue;
            ++t.generation;t.task=std::move(task);t.interval=interval;t.due=*d;t.enabled=enabled;
            if(enabled)wake();return TimerId{i,t.generation};
        }return {};
    }
    bool enable(TimerId id,std::uint64_t now){
        if(!owner()||closed_||!time(now))return false;
        auto* t=timer(id);if(!t)return false;if(t->enabled)return true;
        auto d=due(now,t->interval);if(!d)return false;t->due=*d;t->enabled=true;wake();return true;
    }
    bool disable(TimerId id){
        if(!owner())return false;auto* t=timer(id);if(!t)return false;t->enabled=false;return true;
    }
    bool set_interval(TimerId id,std::uint64_t interval,std::uint64_t now){
        if(!owner()||closed_||!time(now)||!interval)return false;
        auto* t=timer(id);if(!t)return false;
        auto d=due(now,interval);if(!d)return false;t->interval=interval;t->due=*d;wake();return true;
    }
    bool erase(TimerId id){
        if(!owner())return false;auto* t=timer(id);if(!t)return false;t->enabled=false;t->task={};return true;
    }
    // A callback may disable/erase/recreate a timer. Copy only its admitted
    // callable before invocation; never keep a reference across callbacks.
    // Coalesce missed periods rather than flooding a saturated owner queue.
    Poll poll(std::uint64_t now,std::size_t max_tasks=64){
        Poll out;if(!owner()||dispatching_||!time(now)){++out.errors;return out;}
        dispatching_=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{dispatching_};
        if(!closed_){
            for(auto& t:timers_){
                if(!t.enabled||!t.task||t.due>now)continue;
                auto task=t.task;auto next=due(now,t.interval);
                if(next)t.due=*next;else t.enabled=false;
                ++out.timers;try{task();}catch(...){++out.errors;}
                if(closed_)break;
            }
        }
        max_tasks=std::min(max_tasks,task_capacity);
        for(std::size_t i=0;i<max_tasks;++i){
            Task task;
            {std::lock_guard guard(lock_);if(queue_.empty())break;task=std::move(queue_.front());queue_.pop_front();}
            ++out.tasks;try{task();}catch(...){++out.errors;}
        }
        {std::lock_guard guard(lock_);if(!queue_.empty())out.deadline=now;out.drained=closed_&&queue_.empty();}
        if(!closed_)for(auto& t:timers_)if(t.enabled&&(!out.deadline||t.due<*out.deadline))out.deadline=t.due;
        return out;
    }
    // Owner-only shutdown. Closing admission does not silently drop tasks;
    // owner drains accepted work unless explicitly requesting cancellation.
    bool close(bool cancel_pending=false){
        if(!owner())return false;
        std::deque<Task> cancelled;
        {std::lock_guard guard(lock_);closed_=true;if(cancel_pending)queue_.swap(cancelled);}
        for(auto& t:timers_){t.enabled=false;t.task={};}
        wake();return true;
    }
};
}
