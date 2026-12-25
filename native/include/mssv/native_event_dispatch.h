// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/ts_command_results.h"
#include <deque>
#include <functional>
#include <memory>
#include <atomic>
#include <exception>
namespace mssv {
// Owner-driven fan-out completion, no per-handler thread or busy wait.
// A handler may schedule work on an existing executor and return a
// completion token. Each token is one-shot. The owner polls after wakeup.
class NativeEventCompletion {
    // 0 pending, 1 success, 2 failed
    std::atomic<unsigned> state_{0};
public:
    bool finish(bool success)noexcept{
        unsigned expected=0;
        return state_.compare_exchange_strong(expected,success?1u:2u,std::memory_order_acq_rel);
    }
    unsigned state()const noexcept{return state_.load(std::memory_order_acquire);}
};
class NativeEventBatch {
    std::vector<std::shared_ptr<NativeEventCompletion>> entries_;
    bool launch_failed_=false;
public:
    enum class State {pending,success,failed};
    void add(std::shared_ptr<NativeEventCompletion> entry){
        if(entry)entries_.push_back(std::move(entry));else launch_failed_=true;
    }
    void fail()noexcept{launch_failed_=true;}
    State state()const noexcept{
        bool failure=launch_failed_;
        for(const auto& e:entries_){
            const auto v=e->state();if(!v)return State::pending;
            failure|=v!=1;
        }
        return failure?State::failed:State::success;
    }
};
template<class T> class NativeAsyncEvent {
public:
    using Handler=std::function<std::shared_ptr<NativeEventCompletion>(std::shared_ptr<const T>)>;
private:
    struct Entry{std::uint64_t id;Handler handler;};
    std::vector<Entry> handlers_;
    std::uint64_t next_=0;
public:
    std::optional<std::uint64_t> subscribe(Handler handler){
        if(!handler||handlers_.size()>=128||next_==std::numeric_limits<std::uint64_t>::max())return {};
        handlers_.push_back({next_+1,std::move(handler)});return ++next_;
    }
    bool unsubscribe(std::uint64_t id){
        auto i=std::find_if(handlers_.begin(),handlers_.end(),[&](const auto& e){return e.id==id;});
        if(i==handlers_.end())return false;
        handlers_.erase(i);return true;
    }
    NativeEventBatch invoke(std::shared_ptr<const T> value)const{
        NativeEventBatch result;
        if(!value){result.fail();return result;}
        // Snapshot before callbacks; handler may unsubscribe itself.
        auto snapshot=handlers_;
        for(const auto& e:snapshot){
            try{result.add(e.handler(value));}catch(...){result.fail();}
        }
        return result;
    }
};
// Bounded FIFO owned by an existing serialized executor. No extra
// thread per bot. Failed handler clears queued events; explicit restart
// required. The connection owner treats overflow as an admission fault.
class NativeEventDispatcher {
public:
    using Handler=std::function<bool(const ts::NativeNotification&)>;
    enum class Result {idle,handled,closed,failed};
private:
    std::deque<ts::NativeNotification> queue_;
    Handler handler_;
    std::size_t capacity_;
    bool running_=false,dispatching_=false;
public:
    explicit NativeEventDispatcher(std::size_t capacity=128):capacity_(capacity){
        if(!capacity||capacity>4096)throw std::invalid_argument("invalid event capacity");
    }
    bool start(Handler handler){
        if(running_||dispatching_||!handler)return false;
        handler_=std::move(handler);running_=true;return true;
    }
    bool enqueue(ts::NativeNotification value){
        if(!running_||queue_.size()>=capacity_)return false;
        queue_.push_back(std::move(value));return true;
    }
    std::size_t pending()const noexcept{return queue_.size();}
    Result do_work(){
        if(!running_)return Result::closed;
        if(dispatching_||queue_.empty())return Result::idle;
        auto event=std::move(queue_.front());queue_.pop_front();
        dispatching_=true;bool ok=false;
        try{ok=handler_(event);}catch(...){}
        dispatching_=false;
        if(!ok||!running_){close();return ok?Result::closed:Result::failed;}
        return Result::handled;
    }
    void close()noexcept{
        running_=false;queue_.clear();
        if(!dispatching_)handler_={};
    }
};
}
