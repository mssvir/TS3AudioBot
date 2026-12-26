// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CONNECTION_WORK_QUEUE_H
#define MSSV_TS_CONNECTION_WORK_QUEUE_H
#include "mssv/ts_connection_poll_set.h"
#include "mssv/shared_worker_pool.h"
#include "mssv/linux_worker_wake.h"

namespace mssv::ts {
// Serialized owner adapter. The poll set, registered bots, identity and
// their borrowed storage outlive this queue. Never release a lease or
// access a leased bot externally. Shared identities need independent
// serialization. Workers never call the poll set or command sinks.
template<std::size_t Connections=32,std::size_t Workers=2,std::size_t Jobs=32,
    std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class ConnectionWorkQueue final {
    static_assert(Jobs<=Connections);
public:
    using PollSet=ConnectionPollSet<Connections,SendCapacity,AckCapacity>;
    using Time=typename PollSet::Time;
    using Lease=typename PollSet::WorkLease;
    using CleanupWork=int(*)(void*) noexcept;
    using MediaStart=int(*)(void*,std::stop_token) noexcept;
    static constexpr bool has_slot_per_connection=Jobs==Connections;
    struct ClockSample {Time steady;std::uint64_t unix_seconds;};
    using SampleClock=ClockSample(*)(void*) noexcept;
    enum class WorkAdmission { not_requested,submitted,not_admitted,invalid_budget };
    enum class WorkKind { handshake,media_cleanup,media_start };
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
        std::optional<int> cleanup_result{};
        WorkKind kind=WorkKind::handshake;
        std::optional<int> start_result{};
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
        int control_fd=-1,std::span<pollfd> auxiliary={}) noexcept
    {return set_.wait(now,max_wait_ms,control_fd,can_submit(),fd(),auxiliary);}
    // Capacity includes completed but uncollected jobs. Failed admission
    // returns ownership immediately. A bounded budget applies to one step.
    [[nodiscard]] bool submit(const ConnectionPollItem& item,Time now,std::size_t budget)
    {
        if(!can_submit()||!budget||budget>InitChallenge::max_steps_per_call)return false;
        const auto lease=set_.acquire_work(item,now);
        if(!lease)return false;
        auto& pending=slots_[lease->handle.slot];
        if(pending.start||pending.cleanup){(void)set_.release_work(*lease);return false;}
        pending.handle=lease->handle;
        pending.epoch=lease->epoch;
        pending.attempt=lease->attempt;
        pending.lease=lease;
        pending.budget=budget;
        pending.clock=clock_;
        pending.context=clock_context_;
        return submit_pending(pending);
    }
    // Decoder startup owns detached media only. Keep the confirmed UDP
    // transport available to the poll thread while spawning the process.
    [[nodiscard]] bool submit_media_start(const ConnectionPollItem& item,Time now,
        MediaStart start,void* context)
    {
        if(!start||!can_submit()||!set_.current(item,now))return false;
        const auto plan=set_.snapshot(item.handle,now);
        if(!plan||plan->phase!=ReconnectPhase::connected||!plan->transport||
            plan->transport->phase!=OwnedConnectionPhase::connected||plan->report_failure||
            plan->recover||plan->confirm)return false;
        auto& pending=slots_[item.handle.slot];
        if(pending.lease||pending.start||pending.cleanup)return false;
        pending.handle=item.handle;
        pending.epoch=plan->epoch;
        pending.attempt=plan->transport->attempt;
        pending.start=start;
        pending.context=context;
        return submit_pending(pending);
    }
    // Keep an active transport available. If it has retired while media
    // work is outstanding, suppress reconnect until the worker returns.
    [[nodiscard]] bool hold_media_work(ConnectionPollHandle handle,Time now) noexcept
    {
        if(handle.slot>=slots_.size())return false;
        auto& pending=slots_[handle.slot];
        if((!pending.start&&!pending.cleanup)||pending.handle!=handle)return false;
        if(pending.lease)return true;
        const auto plan=set_.snapshot(handle,now);
        if(plan&&plan->phase==ReconnectPhase::connected)return true;
        pending.lease=set_.acquire_cleanup(handle,now);
        return pending.lease.has_value();
    }
    // The target has been detached from the reactor. The owner must wait
    // for the completion before reusing or destroying its media storage.
    [[nodiscard]] bool submit_cleanup(ConnectionPollHandle handle,Time now,
        CleanupWork cleanup,void* context)
    {
        if(!cleanup||!can_submit()||handle.slot>=slots_.size())return false;
        auto& pending=slots_[handle.slot];
        if(pending.lease||pending.start||pending.cleanup)return false;
        const auto plan=set_.snapshot(handle,now);
        if(!plan)return false;
        if(plan->phase!=ReconnectPhase::connected){
            pending.lease=set_.acquire_cleanup(handle,now);
            if(!pending.lease)return false;
        }
        pending.handle=handle;
        pending.epoch=plan->epoch;
        pending.attempt=plan->transport?plan->transport->attempt:0;
        pending.cleanup=cleanup;
        pending.context=context;
        return submit_pending(pending);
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
        auto& pending=slots_[done->token-1];
        const bool released=!pending.lease||set_.release_work(*pending.lease);
        const Completion result{pending.handle,pending.epoch,pending.attempt,
            done->state,pending.step,released,pending.cleanup_result,pending.start?WorkKind::media_start:
            pending.cleanup?WorkKind::media_cleanup:WorkKind::handshake,pending.start_result};
        pending={};--outstanding_;return result;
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
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,int control_fd=-1,
        std::span<pollfd> auxiliary={})
    {
        Iteration out{};
        // Invalid caller input must not mutate any connection.
        if(max_wait_ms<0||control_fd< -1||!budget||budget>InitChallenge::max_steps_per_call||
            raw.size()<receive_buffer_limit||scratch.size()<receive_buffer_limit||
            byte_spans_overlap(raw.first(receive_buffer_limit),scratch.first(receive_buffer_limit))){
            out.error=EINVAL;return out;
        }
        out.polled=wait(clock_(clock_context_).steady,max_wait_ms,control_fd,auxiliary);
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
    // Consume ordered messages synchronously on the owner thread. Views
    // borrow caller/connection storage until the callback returns. The
    // sink MUST NOT retain views, reenter the owner, or mutate the bot.
    // False means stop after the delivered message, never replay it.
    using CommandSink=bool(*)(void*,Type,const CommandSessionMessage&,std::string_view) noexcept;
    enum class DrainStatus { idle,budget_exhausted,confirmed,stopped,stale,invalid,failed,deferred };
    struct CommandDrain {
        DrainStatus status=DrainStatus::idle;
        std::size_t count=0;
    };
    [[nodiscard]] CommandDrain drain_commands(const ConnectionPollItem& item,std::size_t budget,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text,
        CommandSink sink,void* context=nullptr)
    {
        using R=DrainStatus;
        using M=SessionGateOutput;
        if(!sink||!budget||budget>CommandAssembly::window_size||
            assembled.size()<CommandAssembly::message_capacity||text.size()<command_text_limit||
            byte_spans_overlap(assembled.first(CommandAssembly::message_capacity),text.first(command_text_limit)))
            return {R::invalid,0};
        if(!item.plan.transport)return {R::stale,0};
        CommandDrain out{};
        bool prefer_low=false;
        while(out.count<budget){
            const auto now=clock_(clock_context_).steady;
            if(now<Time{})return {R::invalid,out.count};
            const auto p=set_.snapshot(item.handle,now);
            if(!p||p->epoch!=item.plan.epoch||p->phase!=item.plan.phase||!p->transport||
                p->transport->attempt!=item.plan.transport->attempt||
                p->transport->fd!=item.plan.transport->fd||
                p->transport->phase!=item.plan.transport->phase)return {R::stale,out.count};
            const auto& tr=*p->transport;
            if(p->recover||p->report_failure||p->confirm||tr.needs_work||
                (tr.deadline&&now>=*tr.deadline))return {R::deferred,out.count};
            if(!tr.normal_command&&!tr.low_command)return {R::idle,out.count};
            // Favor the normal lane during handshake confirmation; after
            // confirmation alternate lanes when both are ready.
            const auto lane=tr.low_command&&(!tr.normal_command||
                (prefer_low&&tr.phase==OwnedConnectionPhase::connected))?Type::command_low:Type::command;
            const auto message=set_.take(item.handle,p->epoch,tr.attempt,now,lane,assembled,text);
            if(message.status==M::failed)return {R::failed,out.count};
            if(message.status==M::invalid||message.status==M::wait)return {R::invalid,out.count};
            ++out.count;
            prefer_low=lane==Type::command;
            if(message.status==M::ignored)continue;
            const bool more=sink(context,lane,message,
                std::string_view(reinterpret_cast<const char*>(text.data()),message.size));
            // Do not deliver post-confirmation records before the owner
            // has observed and committed the lifecycle transition.
            if(message.status==M::confirmed)return {R::confirmed,out.count};
            if(!more)return {R::stopped,out.count};
        }
        return {R::budget_exhausted,out.count};
    }
    // Owner joins before returning ownership. Queued jobs may be
    // cancelled without touching the bot; caller consumes completions
    // and decides whether to close or resume each returned connection.
    void shutdown(){closed_=true;pool_.shutdown();}
private:
    struct Pending {
        std::optional<Lease> lease;
        ConnectionPollHandle handle{};
        std::uint64_t epoch=0,attempt=0;
        std::size_t budget=0;
        SampleClock clock=nullptr;
        void* context=nullptr;
        std::optional<OwnedHandshakeStep> step;
        CleanupWork cleanup=nullptr;
        std::optional<int> cleanup_result{};
        MediaStart start=nullptr;
        std::optional<int> start_result{};
    };
    [[nodiscard]] bool submit_pending(Pending& pending)
    {
        // A slot cannot be reused until its completion has been collected.
        if(!pool_.submit({pending.handle.slot+1,&execute,&pending})){
            if(pending.lease)(void)set_.release_work(*pending.lease);
            pending={};return false;
        }
        ++outstanding_;return true;
    }
    static ClockSample sample_system(void*) noexcept
    {
        const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        return {InitState::Clock::now(),seconds<0?0:static_cast<std::uint64_t>(seconds)};
    }
    static void execute(void* context,std::stop_token stop) noexcept
    {
        auto& pending=*static_cast<Pending*>(context);
        if(pending.start){
            pending.start_result=pending.start(pending.context,stop);
            return;
        }
        if(pending.cleanup){
            pending.cleanup_result=pending.cleanup(pending.context);
            return;
        }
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
