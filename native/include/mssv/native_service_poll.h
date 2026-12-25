// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_SERVICE_POLL_H
#define MSSV_NATIVE_SERVICE_POLL_H
#include "mssv/ts_runtime_poll.h"
#include "mssv/native_http_local_pool.h"

namespace mssv::ts {
// Serialized two-phase service wait. UDP, worker, media, control and
// local HTTP share one poll. The owner processes connection policy and
// applies any lifecycle changes BEFORE delivering a fresh bot snapshot
// to finish_http. Never dispatch a captured HTTP round twice.
// No threads, config, listener creation or automatic reconnect policy.
template<class Queue,class Reactor,class HttpPool>
class NativeServicePoll final {
    static_assert(Reactor::capacity*2+HttpPool::max_poll_fds<=Queue::PollSet::max_aux_fds);
public:
    using Iteration=typename Queue::Iteration;
    using Time=typename HttpPool::Time;
    explicit NativeServicePoll(HttpPool& http) noexcept:http_(http){}
    NativeServicePoll(const NativeServicePoll&)=delete;
    NativeServicePoll& operator=(const NativeServicePoll&)=delete;
    [[nodiscard]] bool pending() const noexcept {return pending_;}
    [[nodiscard]] Iteration wait(Queue& queue,Reactor& reactor,Time now,
        std::uint64_t now_ns,int max_wait_ms,std::size_t budget,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,int control_fd=-1)
    {
        if(pending_||max_wait_ms<0){
            Iteration out{};out.error=pending_?EBUSY:EINVAL;return out;
        }
        round_=http_.prepare(now,max_wait_ms);
        auto out=runtime_.run_once(queue,reactor,now_ns,round_.timeout_ms,
            budget,raw,scratch,control_fd,round_.poll_fds());
        pending_=!out.error&&!out.polled.control_events;
        if(!pending_)round_={};
        return out;
    }
    // Call after applying the returned UDP/worker policy, with freshly
    // sampled time and current owner-thread metadata. No borrowed request
    // or snapshot outlives this call. On shutdown/error discard instead.
    template<std::size_t CatalogCapacity=160>
    [[nodiscard]] bool finish_http(Time now,bool allow_anonymous,
        ActiveApiTokenLookup lookup,void* token_context,
        ApiReadRight right,void* rights_context,
        std::span<const ActiveBotView> active,
        std::span<const OfflineBotTemplateView> templates) noexcept
    {
        if(!pending_)return false;
        pending_=false;
        http_.template dispatch<CatalogCapacity>(round_,now,allow_anonymous,lookup,
            token_context,right,rights_context,active,templates);
        round_={};return true;
    }
    void discard_http() noexcept {pending_=false;round_={};}
private:
    HttpPool& http_;
    RuntimePoll<Queue,Reactor> runtime_{};
    typename HttpPool::Round round_{};
    bool pending_=false;
};
} // namespace mssv::ts
#endif
