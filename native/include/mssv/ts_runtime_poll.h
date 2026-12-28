// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_RUNTIME_POLL_H
#define MSSV_TS_RUNTIME_POLL_H
#include "mssv/playback_reactor.h"
#include "mssv/ts_connection_work_queue.h"
#include <algorithm>

namespace mssv::ts {
// One owner wait for decoder pipes, audio deadlines, connection sockets,
// control and shared worker completions. No second poll, new thread or
// allocation. Caller supplies playback monotonic time from the same clock
// used for its reactor, sampled immediately before this call.
// This deliberately only marks media readiness: caller consumes returned
// connection policy/completions, applies stop/reconnect, forwards accepted
// sends to the corresponding playback sink, then runs playback with fresh time.
// Never tick media on control/error; never retain/reenter borrowed fds.
template<class Queue,class Reactor>
class RuntimePoll final {
    static_assert(Reactor::capacity*2<=Queue::PollSet::max_aux_fds);
public:
    using Iteration=typename Queue::Iteration;
    [[nodiscard]] Iteration run_once(Queue& queue,Reactor& reactor,
        std::uint64_t now_ns,int max_wait_ms,std::size_t budget,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,int control_fd=-1,
        std::span<pollfd> additional={})
    {
        for(auto& fd:additional)fd.revents=0;
        if(max_wait_ms<0||additional.size()>Queue::PollSet::max_aux_fds-Reactor::capacity*2){Iteration out{};out.error=EINVAL;return out;}
        using Token=typename Reactor::Token;
        struct Entry {Token token{};bool write=false;};
        std::array<pollfd,Queue::PollSet::max_aux_fds> fds{};
        std::array<Entry,Reactor::capacity*2> entries{};
        std::size_t count=0;
        int timeout=max_wait_ms;
        const auto append=[&](int fd,short events,Token token,bool write){
            entries[count]={token,write};fds[count++]={fd,events,0};
        };
        for(std::size_t i=0;i<Reactor::capacity;++i){
            const auto token=reactor.token_at(i);
            if(!token)continue;
            const auto interest=reactor.interest(*token);
            if(!interest)continue;
            if(interest->immediate)timeout=0;
            if(interest->deadline_ns){
                const auto deadline=*interest->deadline_ns;
                const auto delta=deadline>now_ns?deadline-now_ns:0;
                const auto ms=delta/1'000'000+(delta%1'000'000!=0?1u:0u);
                timeout=static_cast<int>(std::min<std::uint64_t>(ms,static_cast<std::uint64_t>(timeout)));
            }
            if(interest->read_fd>=0)append(interest->read_fd,POLLIN,*token,false);
            if(interest->write_fd>=0)append(interest->write_fd,POLLOUT,*token,true);
        }
        for(std::size_t i=0;i<additional.size();++i)fds[count+i]=additional[i];
        auto out=queue.run_once(timeout,budget,raw,scratch,control_fd,
            std::span{fds}.first(count+additional.size()));
        if(out.error||out.polled.control_events)return out;
        for(std::size_t i=0;i<additional.size();++i)additional[i].revents=fds[count+i].revents;
        for(std::size_t i=0;i<count;++i){
            const auto events=fds[i].revents;
            const auto entry=entries[i];
            if(events&POLLNVAL)(void)reactor.notify_io_error(entry.token,fds[i].fd,EBADF);
            else if(entry.write){
                if(events&(POLLERR|POLLHUP))(void)reactor.notify_io_error(entry.token,fds[i].fd,EPIPE);
                else if(events&POLLOUT)(void)reactor.notify_writable(entry.token,fds[i].fd);
            }else if(events&(POLLIN|POLLHUP|POLLERR)){
                // Preserve readable bytes ahead of EOF.
                (void)reactor.notify_readable(entry.token,fds[i].fd);
            }
        }
        return out;
    }
};
} // namespace mssv::ts
#endif
