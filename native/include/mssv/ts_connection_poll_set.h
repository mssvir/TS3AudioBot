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
    stale,invalid,idle,recover,report_failure,confirm,retry,work,transport_error,io
};
struct ConnectionDispatch {
    ConnectionDispatchKind kind=ConnectionDispatchKind::idle;
    std::optional<OwnedConnectionIo> io;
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
    using Bot=OwnedReconnect<SendCapacity,AckCapacity>;
    struct Round {
        std::array<ConnectionPollItem,Capacity> items{};
        std::size_t count=0;
        int error=0;
        short control_events=0;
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
        if(!find(h))return false;
        slots_[h.slot].bot=nullptr;return true;
    }
    // Never dispatch an event solely by fd: the kernel can reuse it.
    [[nodiscard]] bool current(const ConnectionPollItem& item,Time now) const noexcept
    {
        const auto* bot=find(item.handle);
        if(!bot)return false;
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
        if(!due&&!read&&!write)return {K::idle,{}};
        const auto result=bot->service_io(p.epoch,t.attempt,now,read,write,raw,scratch);
        return {K::io,result};
    }
    // A caller-owned control fd (e.g. eventfd) can wake a blocking round.
    // max_wait_ms is an explicit finite bound; negative values reject.
    // Deadline conversion rounds UP to avoid sub-ms busy polling.
    // EINTR is reported, not retried with a stale time snapshot.
    [[nodiscard]] Round wait(Time now,int max_wait_ms,int control_fd=-1) noexcept
    {
        Round out{};
        if(now<Time{}||max_wait_ms<0||control_fd< -1){out.error=EINVAL;return out;}
        std::array<pollfd,Capacity+1> fds{};
        std::array<std::size_t,Capacity> mapping{};
        std::size_t nfds=0;
        int timeout=max_wait_ms;
        if(control_fd>=0)fds[nfds++]={control_fd,POLLIN,0};
        const auto clamp_ms=[&](std::uint64_t delay){
            if(delay<static_cast<std::uint64_t>(timeout))timeout=static_cast<int>(delay);
        };
        const auto now_ms=static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        for(std::size_t n=0;n<Capacity;++n){
            const auto i=(cursor_+n)%Capacity;
            const auto& s=slots_[i];
            if(!s.bot)continue;
            auto& item=out.items[out.count];
            item.handle={i,s.generation};item.plan=s.bot->plan(now);
            const auto& p=item.plan;
            if(p.recover||p.report_failure||p.confirm)timeout=0;
            if(p.retry_deadline_ms)clamp_ms(*p.retry_deadline_ms>now_ms?*p.retry_deadline_ms-now_ms:0);
            if(p.transport){
                const auto& t=*p.transport;
                if(t.needs_work)timeout=0;
                if(t.deadline){
                    if(*t.deadline<=now)timeout=0;
                    else {
                        const auto ms=std::chrono::ceil<std::chrono::milliseconds>(*t.deadline-now).count();
                        clamp_ms(static_cast<std::uint64_t>(ms));
                    }
                }
                // Even events==0 observes ERR/HUP/NVAL. Control fd must
                // be independent from every borrowed connection socket.
                if(t.fd<0||t.fd==control_fd){out.error=EINVAL;return out;}
                short events=0;
                if(t.read_interest)events|=POLLIN;
                if(t.write_interest)events|=POLLOUT;
                mapping[nfds-(control_fd>=0?1:0)]=out.count;
                fds[nfds++]={t.fd,events,0};
            }
            ++out.count;
        }
        cursor_=(cursor_+1)%Capacity;
        if(::poll(fds.data(),static_cast<nfds_t>(nfds),timeout)<0){out.error=errno;return out;}
        const std::size_t base=control_fd>=0?1:0;
        if(base)out.control_events=fds[0].revents;
        for(std::size_t j=base;j<nfds;++j)out.items[mapping[j-base]].revents=fds[j].revents;
        return out;
    }
private:
    struct Slot {Bot* bot=nullptr;std::uint64_t generation=0;};
    [[nodiscard]] Bot* find(ConnectionPollHandle h) const noexcept
    {
        return h.slot<Capacity&&h.generation&&slots_[h.slot].generation==h.generation?
            slots_[h.slot].bot:nullptr;
    }
    std::array<Slot,Capacity> slots_{};
    std::size_t cursor_=0;
};
} // namespace mssv::ts
#endif
