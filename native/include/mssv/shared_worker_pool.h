// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_SHARED_WORKER_POOL_H
#define MSSV_SHARED_WORKER_POOL_H
#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace mssv {
struct WorkerJob {
    std::uint64_t token=0;
    void (*run)(void*,std::stop_token) noexcept=nullptr;
    void* context=nullptr;
};
enum class WorkerCompletionState { finished,cancelled };
struct WorkerCompletion {std::uint64_t token;WorkerCompletionState state;};
// A nonblocking, noexcept notification after publishing completion(s).
// Context must outlive the pool, including shutdown. May be called on
// multiple workers concurrently; must not call back into the pool.
using WorkerWake=void(*)(void*) noexcept;
// Fixed outstanding capacity (queued + running + completed). Callbacks
// must own or borrow valid context until completion is collected. Only the
// serialized lifecycle owner calls shutdown/destructor; callbacks must not
// call shutdown or wait on work from this pool. Running jobs are cooperative:
// shutdown requests stop and joins them, but cannot force their return.
// This pool does not make connection objects thread-safe.
template<std::size_t Workers=2,std::size_t Capacity=32>
class SharedWorkerPool final {
    static_assert(Workers>0&&Workers<=32&&Capacity>=Workers&&Capacity<=1024);
public:
    explicit SharedWorkerPool(WorkerWake wake=nullptr,void* context=nullptr)
        :wake_(wake),wake_context_(context)
    {
        for(auto& thread:threads_)
            thread=std::jthread([this](std::stop_token stop){worker(stop);});
    }
    ~SharedWorkerPool(){shutdown();}
    SharedWorkerPool(const SharedWorkerPool&)=delete;
    SharedWorkerPool& operator=(const SharedWorkerPool&)=delete;
    [[nodiscard]] bool submit(WorkerJob job)
    {
        if(!job.token||!job.run)return false;
        {
            std::lock_guard lock(mutex_);
            if(closing_)return false;
            for(const auto& slot:slots_)
                if(slot.state!=State::free&&slot.job.token==job.token)return false;
            std::size_t i=0;
            for(;i<Capacity;++i)if(slots_[i].state==State::free)break;
            if(i==Capacity)return false;
            slots_[i]={job,State::queued};
            queue_[(head_+queued_)%Capacity]=i;++queued_;
        }
        cv_.notify_one();return true;
    }
    [[nodiscard]] std::optional<WorkerCompletion> take()
    {
        std::lock_guard lock(mutex_);
        for(auto& slot:slots_){
            if(slot.state!=State::finished&&slot.state!=State::cancelled)continue;
            const WorkerCompletion result{slot.job.token,slot.state==State::finished?
                WorkerCompletionState::finished:WorkerCompletionState::cancelled};
            slot={};return result;
        }
        return std::nullopt;
    }
    void shutdown()
    {
        bool cancelled=false;
        {
            std::lock_guard lock(mutex_);
            closing_=true;
            for(auto& slot:slots_)if(slot.state==State::queued){
                slot.state=State::cancelled;cancelled=true;
            }
            queued_=0;
        }
        if(cancelled)notify_completion();
        for(auto& thread:threads_)thread.request_stop();
        cv_.notify_all();
        for(auto& thread:threads_)if(thread.joinable())thread.join();
    }
private:
    enum class State { free,queued,running,finished,cancelled };
    struct Slot {WorkerJob job{};State state=State::free;};
    void worker(std::stop_token stop)
    {
        for(;;){
            std::size_t i;
            WorkerJob job;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock,stop,[this]{return closing_||queued_!=0;});
                if(closing_||stop.stop_requested())return;
                i=queue_[head_];head_=(head_+1)%Capacity;--queued_;
                slots_[i].state=State::running;job=slots_[i].job;
            }
            job.run(job.context,stop);
            {
                std::lock_guard lock(mutex_);
                slots_[i].state=State::finished;
            }
            notify_completion();
        }
    }
    void notify_completion() noexcept
    {if(wake_)wake_(wake_context_);}
    const WorkerWake wake_;
    void* const wake_context_;
    std::mutex mutex_;
    std::condition_variable_any cv_;
    std::array<Slot,Capacity> slots_{};
    std::array<std::size_t,Capacity> queue_{};
    std::size_t head_=0,queued_=0;
    bool closing_=false;
    // Last member: partial construction unwinds threads before shared state.
    std::array<std::jthread,Workers> threads_{};
};
} // namespace mssv
#endif
