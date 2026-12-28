// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CONNECTION_POLL_SET_H
#define MSSV_TS_CONNECTION_POLL_SET_H
#include "mssv/ts_owned_reconnect.h"
#include <climits>
#include <poll.h>

namespace mssv::ts {
struct ConnectionPollHandle {
    std::size_t slot=0;
    std::uint64_t generation=0;
    bool operator==(const ConnectionPollHandle&) const = default;
};
struct ConnectionPollItem {
    ConnectionPollHandle handle{};
    OwnedReconnectPlan plan{};
    short revents=0;
};
enum class ConnectionDispatchKind {
    stale,invalid,idle,recover,report_failure,confirm,retry,work,transport_error,io,command
};
struct ConnectionDispatch {
    ConnectionDispatchKind kind=ConnectionDispatchKind::idle;
    std::optional<OwnedConnectionIo> io;
    bool normal_command=false,low_command=false;
};
// Shared bounded Linux poll set. All attachments are borrowed and must
// outlive registration. Serialize attach/detach, wait and subsequent
// dispatch on one owner; do not mutate connections concurrently in poll.
// Results capture both slot generation and logical/transport epochs.
// Caller revalidates before dispatch, supplies fresh monotonic time,
// drains admitted commands, classifies failures and executes owner work.
// One snapshot per slot per round, rotating order, no per-bot thread,
// dynamic allocation, DNS, launch credentials or callback reentry.
template<std::size_t Capacity=32,std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class ConnectionPollSet final {
    static_assert(Capacity>0&&Capacity<=1024);
public:
    using Time=InitState::Time;
    static constexpr std::size_t max_aux_fds=512;
    using Bot=OwnedReconnect<SendCapacity,AckCapacity>;
    // Owner-issued exclusive handoff. Do not copy into multiple jobs.
    // The worker may call run once, with freshly sampled clocks. The
    // reactor must not access the bot or its borrowed state until it
    // observes synchronized completion (or knows submission failed).
    struct WorkLease {
        ConnectionPollHandle handle{};
        std::uint64_t ticket=0,epoch=0,attempt=0;
        Bot* bot=nullptr;
        [[nodiscard]] OwnedHandshakeStep run(Time now,std::uint64_t unix_seconds,
            std::size_t puzzle_budget,std::stop_token stop={}) const noexcept
        {
            if(!bot||!ticket||!attempt)return OwnedHandshakeStep::stale;
            return bot->service_work(epoch,attempt,now,unix_seconds,puzzle_budget,stop);
        }
    };
    ConnectionPollSet()=default;
    ConnectionPollSet(const ConnectionPollSet&)=delete;
    ConnectionPollSet& operator=(const ConnectionPollSet&)=delete;
    struct Round {
        std::array<ConnectionPollItem,Capacity> items{};
        std::size_t count=0;
        int error=0;
        short control_events=0;
        short worker_events=0;
    };
    [[nodiscard]] std::optional<ConnectionPollHandle> attach(Bot& bot) noexcept
    {
        for(const auto& s:slots_)if(s.bot==&bot)return std::nullopt;
        for(std::size_t i=0;i<Capacity;++i){
            auto& s=slots_[i];
            if(!s.bot&&s.generation!=std::numeric_limits<std::uint64_t>::max()){
                ++s.generation;s.bot=&bot;return ConnectionPollHandle{i,s.generation};
            }
        }
        return std::nullopt;
    }
    [[nodiscard]] bool detach(ConnectionPollHandle h) noexcept
    {
        if(!find(h)||slots_[h.slot].work_ticket)return false;
        slots_[h.slot].bot=nullptr;return true;
    }
    // Serialized application/lifecycle boundary. Never touch a leased
    // connection, even to inspect its logical epoch. No implicit retry,
    // failure classification or reentrant application callback.
    [[nodiscard]] CommandSessionMessage take(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now,Type lane,std::span<std::uint8_t> assembled,
        std::span<std::uint8_t> text) noexcept
    {
        auto* bot=available(h);
        return bot?bot->take(epoch,attempt,now,lane,assembled,text):CommandSessionMessage{};
    }
    // Only the serialized owner may stage an explicitly permitted audio
    // packet for the current confirmed connection. Never access a lease.
    [[nodiscard]] bool discard_staged_voice(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now) noexcept
    {
        auto* bot=available(h);
        return bot&&bot->discard_staged_voice(epoch,attempt,now);
    }
    [[nodiscard]] VoiceStageStatus stage_voice(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now,VoiceCodec codec,std::span<const std::uint8_t> audio) noexcept
    {
        auto* bot=available(h);
        return bot?bot->stage_voice(epoch,attempt,now,codec,audio):VoiceStageStatus::not_ready;
    }
    [[nodiscard]] VoiceStageStatus stage_whisper(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now,VoiceCodec codec,std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept
    {
        auto* bot=available(h);
        return bot?bot->stage_whisper(epoch,attempt,now,codec,channels,clients,audio):VoiceStageStatus::not_ready;
    }
    [[nodiscard]] VoiceStageStatus stage_group_whisper(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now,VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept
    {
        auto* bot=available(h);
        return bot?bot->stage_group_whisper(epoch,attempt,now,codec,type,target,target_id,audio):VoiceStageStatus::not_ready;
    }
    [[nodiscard]] TrackedSendResult request(ConnectionPollHandle h,std::uint64_t epoch,
        std::uint64_t attempt,Time now,std::string_view command,std::span<const CommandField> fields,
        std::uint64_t token,std::uint64_t timeout,std::span<char> scratch) noexcept
    {
        auto* bot=available(h);
        return bot?bot->request(epoch,attempt,now,command,fields,token,timeout,scratch):
            TrackedSendResult{TrackedSendStatus::not_ready,{}};
    }
    [[nodiscard]] std::optional<CommandRequest> recover(ConnectionPollHandle h,std::uint64_t epoch) noexcept
    {auto* bot=available(h);return bot?bot->recover(epoch):std::nullopt;}
    [[nodiscard]] bool start(ConnectionPollHandle h,Time now,const ReconnectLaunch& launch) noexcept
    {auto* bot=available(h);return bot&&bot->start(now,launch);}
    [[nodiscard]] bool confirm(ConnectionPollHandle h,std::uint64_t epoch,Time now) noexcept
    {auto* bot=available(h);return bot&&bot->confirmed(epoch,now);}
    [[nodiscard]] bool fail(ConnectionPollHandle h,std::uint64_t epoch,ReconnectReason reason,Time now) noexcept
    {auto* bot=available(h);return bot&&bot->failed(epoch,reason,now);}
    [[nodiscard]] bool retry(ConnectionPollHandle h,std::uint64_t epoch,Time now,const ReconnectLaunch& launch) noexcept
    {auto* bot=available(h);return bot&&bot->retry(epoch,now,launch);}
    [[nodiscard]] bool stop(ConnectionPollHandle h,std::uint64_t epoch) noexcept
    {auto* bot=available(h);return bot&&bot->stop(epoch);}
    // Inspect only an unleased, still registered connection.
    [[nodiscard]] std::optional<OwnedReconnectPlan> snapshot(ConnectionPollHandle h,Time now) const noexcept
    {const auto* bot=available(h);return bot?std::optional<OwnedReconnectPlan>{bot->plan(now)}:std::nullopt;}
    // Never dispatch an event solely by fd: the kernel can reuse it.
    [[nodiscard]] bool current(const ConnectionPollItem& item,Time now) const noexcept
    {
        const auto* bot=find(item.handle);
        if(!bot||slots_[item.handle.slot].work_ticket)return false;
        const auto p=bot->plan(now);
        if(p.epoch!=item.plan.epoch||p.phase!=item.plan.phase||
            p.transport.has_value()!=item.plan.transport.has_value())return false;
        return !p.transport||(p.transport->attempt==item.plan.transport->attempt&&
            p.transport->fd==item.plan.transport->fd);
    }
    // One dispatch per item from a successful poll round, on the same
    // serialized owner. Recompute plan using fresh time after poll.
    // Report policy/work actions explicitly; never infer disconnect reason
    // from a generic I/O result, launch a retry or run puzzle work here.
    [[nodiscard]] ConnectionDispatch dispatch_one(const ConnectionPollItem& item,Time now,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
    {
        using K=ConnectionDispatchKind;
        if(now<Time{})return {K::invalid,{}};
        if(!current(item,now))return {K::stale,{}};
        auto* bot=find(item.handle);
        const auto p=bot->plan(now);
        if(p.recover)return {K::recover,{}};
        if(p.report_failure)return {K::report_failure,{}};
        if(p.confirm)return {K::confirm,{}};
        if(p.retry_deadline_ms){
            const auto ms=static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
            if(ms>=*p.retry_deadline_ms)return {K::retry,{}};
        }
        if(!p.transport)return {K::idle,{}};
        const auto& t=*p.transport;
        // A hard socket error is not readiness. The lifecycle owner
        // classifies it and closes the matching attempt.
        if(item.revents&(POLLERR|POLLHUP|POLLNVAL))return {K::transport_error,{}};
        // Honor both the registered interest and the fresh plan. Never
        // reuse a readiness bit for a phase that did not request it.
        const auto& captured=*item.plan.transport;
        if(t.phase!=captured.phase)return {K::stale,{}};
        const bool read=captured.read_interest&&t.read_interest&&(item.revents&POLLIN);
        const bool write=captured.write_interest&&t.write_interest&&(item.revents&POLLOUT);
        const bool due=t.deadline&&now>=*t.deadline;
        if(!due&&t.needs_work)return {K::work,{}};
        // Ready ordered commands need no additional socket input. Preserve
        // hard deadlines and error handling; owner drains at most its
        // bounded budget per round before allowing new ordinary I/O.
        if(!due&&(t.normal_command||t.low_command))
            return {K::command,{},t.normal_command,t.low_command};
        if(!due&&!read&&!write)return {K::idle,{}};
        const auto result=bot->service_io(p.epoch,t.attempt,now,read,write,raw,scratch);
        return {K::io,result};
    }
    // Reserve exactly one handshake work action. From this point wait(),
    // current(), dispatch_one() and detach() must not inspect or mutate
    // the borrowed bot until the owner returns the lease after completion.
    [[nodiscard]] std::optional<WorkLease> acquire_work(const ConnectionPollItem& item,Time now) noexcept
    {
        if(now<Time{}||!current(item,now)||
            next_work_ticket_==std::numeric_limits<std::uint64_t>::max())return std::nullopt;
        auto* bot=find(item.handle);
        const auto p=bot->plan(now);
        if(p.recover||p.report_failure||p.confirm||!p.transport||
            !p.transport->needs_work||p.transport->phase!=OwnedConnectionPhase::bootstrap||
            (p.transport->deadline&&now>=*p.transport->deadline)||
            (item.revents&(POLLERR|POLLHUP|POLLNVAL)))return std::nullopt;
        const auto ticket=++next_work_ticket_;
        slots_[item.handle.slot].work_ticket=ticket;
        return WorkLease{item.handle,ticket,p.epoch,p.transport->attempt,bot};
    }
    // Hide a retired transport's retry deadline while its detached media
    // is on a worker. Cleanup leases never run transport work.
    [[nodiscard]] std::optional<WorkLease> acquire_cleanup(ConnectionPollHandle h,Time now) noexcept
    {
        auto* bot=available(h);
        if(!bot||next_work_ticket_==std::numeric_limits<std::uint64_t>::max())return {};
        const auto p=bot->plan(now);
        if(p.phase!=ReconnectPhase::stopped&&p.phase!=ReconnectPhase::waiting)return {};
        const auto ticket=++next_work_ticket_;
        slots_[h.slot].work_ticket=ticket;
        return WorkLease{h,ticket,p.epoch,0,bot};
    }
    // Call only AFTER a synchronized worker completion/cancellation or
    // failed admission. No implicit cancellation or join takes place.
    [[nodiscard]] bool release_work(const WorkLease& lease) noexcept
    {
        if(!lease.ticket||!lease.bot||find(lease.handle)!=lease.bot||
            slots_[lease.handle.slot].work_ticket!=lease.ticket)return false;
        slots_[lease.handle.slot].work_ticket=0;return true;
    }
    // Independent application and worker-completion fds can wake a round.
    // Both are borrowed for polling only; neither is drained here.
    // max_wait_ms is an explicit finite bound; negative values reject.
    // Deadline conversion rounds UP to avoid sub-ms busy polling.
    // When the worker queue cannot admit work, suppress only immediate
    // work wakeups. Keep the work plan visible and preserve socket, control,
    // lifecycle and hard deadline wakeups. Recompute admission each round;
    // use a finite bound and collect worker completions even on timeout.
    // Optional independent auxiliary descriptors (e.g. PCM pipes) share
    // this same wait. Caller owns them and their deadline bound. Only
    // POLLIN/POLLOUT interests are accepted; never alias connection or
    // wake descriptors. Bounded input revents are cleared even on failure.
    // EINTR is reported, not retried with a stale time snapshot.
    [[nodiscard]] Round wait(Time now,int max_wait_ms,int control_fd=-1,
        bool work_admission=true,int worker_fd=-1,std::span<pollfd> auxiliary={}) noexcept
    {
        Round out{};
        if(auxiliary.size()>max_aux_fds){out.error=EINVAL;return out;}
        for(auto& fd:auxiliary)fd.revents=0;
        if(now<Time{}||max_wait_ms<0||control_fd< -1||worker_fd< -1||
            (control_fd>=0&&control_fd==worker_fd)){out.error=EINVAL;return out;}
        for(std::size_t i=0;i<auxiliary.size();++i){
            const auto& fd=auxiliary[i];
            if(fd.fd<0||fd.fd==control_fd||fd.fd==worker_fd||
                !fd.events||(fd.events&~(POLLIN|POLLOUT))){out.error=EINVAL;return out;}
            for(std::size_t j=0;j<i;++j)
                if(fd.fd==auxiliary[j].fd){out.error=EINVAL;return out;}
        }
        std::array<pollfd,Capacity+2+max_aux_fds> fds{};
        std::array<std::size_t,Capacity> mapping{};
        std::size_t nfds=0;
        int timeout=max_wait_ms;
        if(control_fd>=0)fds[nfds++]={control_fd,POLLIN,0};
        if(worker_fd>=0)fds[nfds++]={worker_fd,POLLIN,0};
        const std::size_t base=nfds;
        const auto clamp_ms=[&](std::uint64_t delay){
            if(delay<static_cast<std::uint64_t>(timeout))timeout=static_cast<int>(delay);
        };
        const auto now_ms=static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        for(std::size_t n=0;n<Capacity;++n){
            const auto i=(cursor_+n)%Capacity;
            const auto& s=slots_[i];
            if(!s.bot||s.work_ticket)continue;
            auto& item=out.items[out.count];
            item.handle={i,s.generation};item.plan=s.bot->plan(now);
            const auto& p=item.plan;
            if(p.recover||p.report_failure||p.confirm)timeout=0;
            if(p.retry_deadline_ms)clamp_ms(*p.retry_deadline_ms>now_ms?*p.retry_deadline_ms-now_ms:0);
            if(p.transport){
                const auto& t=*p.transport;
                if((t.needs_work&&work_admission)||t.normal_command||t.low_command)timeout=0;
                if(t.deadline){
                    if(*t.deadline<=now)timeout=0;
                    else {
                        const auto ms=std::chrono::ceil<std::chrono::milliseconds>(*t.deadline-now).count();
                        clamp_ms(static_cast<std::uint64_t>(ms));
                    }
                }
                // Even events==0 observes ERR/HUP/NVAL. Wake descriptors
                // must be independent from every borrowed connection socket.
                if(t.fd<0||t.fd==control_fd||t.fd==worker_fd){out.error=EINVAL;return out;}
                for(const auto& fd:auxiliary)
                    if(fd.fd==t.fd){out.error=EINVAL;return out;}
                short events=0;
                if(t.read_interest)events|=POLLIN;
                if(t.write_interest)events|=POLLOUT;
                mapping[nfds-base]=out.count;
                fds[nfds++]={t.fd,events,0};
            }
            ++out.count;
        }
        const auto connection_end=nfds;
        for(const auto& fd:auxiliary)fds[nfds++]=fd;
        cursor_=(cursor_+1)%Capacity;
        if(::poll(fds.data(),static_cast<nfds_t>(nfds),timeout)<0){out.error=errno;return out;}
        if(control_fd>=0)out.control_events=fds[0].revents;
        if(worker_fd>=0)out.worker_events=fds[control_fd>=0?1:0].revents;
        for(std::size_t j=base;j<connection_end;++j)out.items[mapping[j-base]].revents=fds[j].revents;
        for(std::size_t j=0;j<auxiliary.size();++j)auxiliary[j].revents=fds[connection_end+j].revents;
        return out;
    }
private:
    struct Slot {Bot* bot=nullptr;std::uint64_t generation=0,work_ticket=0;};
    [[nodiscard]] Bot* find(ConnectionPollHandle h) const noexcept
    {
        return h.slot<Capacity&&h.generation&&slots_[h.slot].generation==h.generation?
            slots_[h.slot].bot:nullptr;
    }
    [[nodiscard]] Bot* available(ConnectionPollHandle h) const noexcept
    {
        auto* bot=find(h);
        return bot&&!slots_[h.slot].work_ticket?bot:nullptr;
    }
    std::array<Slot,Capacity> slots_{};
    std::size_t cursor_=0;
    std::uint64_t next_work_ticket_=0;
};
} // namespace mssv::ts
#endif
