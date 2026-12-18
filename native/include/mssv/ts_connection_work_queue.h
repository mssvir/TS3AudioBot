// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CONNECTION_WORK_QUEUE_H
#define MSSV_TS_CONNECTION_WORK_QUEUE_H
#include "mssv/ts_connection_poll_set.h"
#include "mssv/shared_worker_pool.h"
#include "mssv/linux_worker_wake.h"
#include <exception>

namespace mssv::ts {
// Serialized owner adapter. The poll set, registered bots, identity and
// their borrowed storage outlive this queue. Never release a lease or
// access a leased bot externally. Shared identities need independent
// serialization. No worker calls the poll set or application callbacks.
template<std::size_t Connections=32,std::size_t Workers=2,std::size_t Jobs=32,
    std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class ConnectionWorkQueue final {
    static_assert(Jobs<=Connections);
public:
    using PollSet=ConnectionPollSet<Connections,SendCapacity,AckCapacity>;
    using Time=typename PollSet::Time;
    using Lease=typename PollSet::WorkLease;
    struct ClockSample {Time steady;std::uint64_t unix_seconds;};
    using SampleClock=ClockSample(*)(void*) noexcept;
    enum class WorkAdmission { not_requested,submitted,not_admitted,invalid_budget };
    struct Dispatch {
        ConnectionDispatch connection;
        WorkAdmission admission=WorkAdmission::not_requested;
    };
    struct Completion {
        ConnectionPollHandle handle;
        std::uint64_t epoch,attempt;
        WorkerCompletionState state;
        std::optional<OwnedHandshakeStep> step;
        bool released;
    };
    explicit ConnectionWorkQueue(PollSet& set,SampleClock clock=nullptr,void* context=nullptr)
        :set_(set),clock_(clock?clock:&sample_system),clock_context_(context),
         pool_(&LinuxWorkerWake::notify,&wake_) {}
    ~ConnectionWorkQueue(){shutdown();while(take()){}}
    ConnectionWorkQueue(const ConnectionWorkQueue&)=delete;
    ConnectionWorkQueue& operator=(const ConnectionWorkQueue&)=delete;
    [[nodiscard]] int fd() const noexcept {return wake_.fd();}
    [[nodiscard]] int wake_error() const noexcept {return wake_.error();}
    [[nodiscard]] bool can_submit() const noexcept
    {return !closed_&&wake_.error()==0&&outstanding_<Jobs;}
    [[nodiscard]] std::size_t outstanding() const noexcept {return outstanding_;}
    // Register the completion wake and current admission state together.
    // The optional application control fd remains independently reported.
    // A finite timeout is required even if the wake descriptor failed;
    // the owner still drains and collects all available completions.
    [[nodiscard]] typename PollSet::Round wait(Time now,int max_wait_ms,
        int control_fd=-1) noexcept
    {return set_.wait(now,max_wait_ms,control_fd,can_submit(),fd());}
    // Capacity includes completed but uncollected jobs. Failed admission
    // returns ownership immediately. A bounded budget applies to one step.
    [[nodiscard]] bool submit(const ConnectionPollItem& item,Time now,std::size_t budget)
    {
        if(!can_submit()||!budget||budget>InitChallenge::max_steps_per_call)return false;
        const auto lease=set_.acquire_work(item,now);
        if(!lease)return false;
        auto& pending=slots_[lease->handle.slot];
        if(pending.lease){(void)set_.release_work(*lease);return false;}
        pending={lease,budget,clock_,clock_context_,{}};
        if(!pool_.submit({lease->ticket,&execute,&pending})){
            (void)set_.release_work(*lease);pending={};return false;
        }
        ++outstanding_;return true;
    }
    // Route one captured item through the same owner dispatch boundary.
    // Only explicit handshake work can acquire a lease. A rejected job
    // leaves the connection with the owner; policy and I/O results remain
    // visible unchanged. Call once per item with freshly sampled time.
    [[nodiscard]] Dispatch dispatch_one(const ConnectionPollItem& item,Time now,
        std::size_t budget,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch)
    {
        Dispatch result{set_.dispatch_one(item,now,raw,scratch)};
        if(result.connection.kind!=ConnectionDispatchKind::work)return result;
        if(!budget||budget>InitChallenge::max_steps_per_call){
            result.admission=WorkAdmission::invalid_budget;return result;
        }
        result.admission=submit(item,now,budget)?WorkAdmission::submitted:WorkAdmission::not_admitted;
        return result;
    }
    // Drain BEFORE taking all available completions, even after shutdown.
    // Always collect on a bounded timeout too, including wake failure.
    [[nodiscard]] bool drain_wake() noexcept {return wake_.drain();}
    [[nodiscard]] std::optional<Completion> take()
    {
        const auto done=pool_.take(); // synchronizes result and bot mutation
        if(!done)return std::nullopt;
        for(auto& pending:slots_){
            if(!pending.lease||pending.lease->ticket!=done->token)continue;
            const auto lease=*pending.lease;
            const bool released=set_.release_work(lease);
            const Completion result{lease.handle,lease.epoch,lease.attempt,
                done->state,pending.step,released};
            pending={};--outstanding_;return result;
        }
        // Unreachable with sole ownership of the private pool.
        std::terminate();
    }
    // Drain-before-collect in one bounded owner operation, even when
    // notification failed or a poll returned no worker readiness.
    // At most Jobs completions can exist; only the owner submits.
    struct CompletionBatch {
        std::array<Completion,Jobs> items{};
        std::size_t count=0;
        bool wake_ok=false;
    };
    [[nodiscard]] CompletionBatch collect()
    {
        CompletionBatch batch{};
        batch.wake_ok=drain_wake();
        while(batch.count<Jobs){
            const auto completion=take();
            if(!completion)break;
            batch.items[batch.count++]=*completion;
        }
        return batch;
    }
    // Bounded owner iteration: poll once, collect completions even on
    // timeout/error, then dispatch each captured item at most once.
    // Control readiness defers connection dispatch so the caller can
    // process stop/configuration first. Policy and message consumption
    // remain caller-owned; the caller must act on every returned result
    // before starting another iteration. Scratch is shared serially.
    struct Iteration {
        typename PollSet::Round polled{};
        CompletionBatch completed{};
        std::array<Dispatch,Connections> dispatched{};
        std::size_t count=0;
        int error=0;
    };
    [[nodiscard]] Iteration run_once(int max_wait_ms,std::size_t budget,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,int control_fd=-1)
    {
        Iteration out{};
        // Invalid caller input must not mutate any connection.
        if(max_wait_ms<0||control_fd< -1||!budget||budget>InitChallenge::max_steps_per_call||
            raw.size()<receive_buffer_limit||scratch.size()<receive_buffer_limit||
            byte_spans_overlap(raw.first(receive_buffer_limit),scratch.first(receive_buffer_limit))){
            out.error=EINVAL;return out;
        }
        out.polled=wait(clock_(clock_context_).steady,max_wait_ms,control_fd);
        out.completed=collect();
        out.error=out.polled.error;
        if(out.error||out.polled.control_events)return out;
        for(std::size_t i=0;i<out.polled.count;++i){
            out.dispatched[i]=dispatch_one(out.polled.items[i],clock_(clock_context_).steady,
                budget,raw,scratch);
            ++out.count;
        }
        return out;
    }
    // Owner joins before returning ownership. Queued jobs may be
    // cancelled without touching the bot; caller consumes completions
    // and decides whether to close or resume each returned connection.
    void shutdown(){closed_=true;pool_.shutdown();}
private:
    struct Pending {
        std::optional<Lease> lease;
        std::size_t budget=0;
        SampleClock clock=nullptr;
        void* context=nullptr;
        std::optional<OwnedHandshakeStep> step;
    };
    static ClockSample sample_system(void*) noexcept
    {
        const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        return {InitState::Clock::now(),seconds<0?0:static_cast<std::uint64_t>(seconds)};
    }
    static void execute(void* context,std::stop_token stop) noexcept
    {
        auto& pending=*static_cast<Pending*>(context);
        const auto now=pending.clock(pending.context);
        pending.step=pending.lease->run(now.steady,now.unix_seconds,pending.budget,stop);
    }
    PollSet& set_;
    const SampleClock clock_;
    void* const clock_context_;
    std::array<Pending,Connections> slots_{};
    std::size_t outstanding_=0;
    bool closed_=false;
    LinuxWorkerWake wake_;
    SharedWorkerPool<Workers,Jobs> pool_;
};
} // namespace mssv::ts
#endif
