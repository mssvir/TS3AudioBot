// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_HTTP_LOCAL_POOL_H
#define MSSV_NATIVE_HTTP_LOCAL_POOL_H
#include "mssv/native_http_read_connection.h"

namespace mssv::ts {
// Serialized owner of a bounded set of local HTTP connections. Listener
// setup is external; no public TCP or filesystem socket creation here.
// Peer UID is checked by the kernel on each accept, not forwarded headers.
// One accept per round, one bounded I/O step per existing connection.
// No extra threads. A generation prevents stale readiness after fd reuse.
template<std::size_t Capacity=8,std::size_t BodyCapacity=65536>
class NativeHttpLocalPool final {
    static_assert(Capacity>0&&Capacity<=128);
public:
    using Connection=NativeHttpReadConnection<BodyCapacity>;
    using Time=typename Connection::Time;
    using Duration=std::chrono::milliseconds;
    static constexpr std::size_t max_poll_fds=Capacity+1;
    struct Round {
        std::array<pollfd,Capacity+1> fds{};
        std::array<std::size_t,Capacity+1> slots{};
        std::array<std::uint64_t,Capacity+1> generations{};
        std::size_t count=0;
        int timeout_ms=0;
        [[nodiscard]] std::span<pollfd> poll_fds() noexcept
        {return std::span{fds}.first(count);}
    };
    NativeHttpLocalPool()=default;
    NativeHttpLocalPool(const NativeHttpLocalPool&)=delete;
    NativeHttpLocalPool& operator=(const NativeHttpLocalPool&)=delete;
    ~NativeHttpLocalPool(){shutdown();}
    // Transfer only a connected-to-kernel, listening AF_UNIX descriptor
    // with nonblocking/CLOEXEC already set. Explicit UID, no default admin.
    [[nodiscard]] bool adopt_listener(int fd,uid_t allowed_uid,Duration lifetime) noexcept
    {
        if(closed_||listener_>=0||fd<0||lifetime.count()<1||lifetime>Duration{60000})
            return false;
        int domain=0,type=0,accepting=0;socklen_t len=sizeof(domain);
        if(getsockopt(fd,SOL_SOCKET,SO_DOMAIN,&domain,&len)!=0||domain!=AF_UNIX)return false;
        len=sizeof(type);
        if(getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&len)!=0||type!=SOCK_STREAM)return false;
        len=sizeof(accepting);
        if(getsockopt(fd,SOL_SOCKET,SO_ACCEPTCONN,&accepting,&len)!=0||!accepting)return false;
        const auto flags=fcntl(fd,F_GETFL),descriptor=fcntl(fd,F_GETFD);
        if(flags<0||!(flags&O_NONBLOCK)||descriptor<0||!(descriptor&FD_CLOEXEC))return false;
        listener_=fd;allowed_uid_=allowed_uid;lifetime_=lifetime;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] Round prepare(Time now,int max_wait_ms) const noexcept
    {
        Round out{};out.timeout_ms=std::max(0,max_wait_ms);
        for(std::size_t i=0;i<Capacity;++i){
            const auto& slot=slots_[i];
            if(!slot.connection)continue;
            const auto& c=*slot.connection;
            const auto remaining=c.deadline()>now?
                std::chrono::ceil<Duration>(c.deadline()-now).count():0;
            out.timeout_ms=static_cast<int>(std::min<std::int64_t>(out.timeout_ms,remaining));
            const auto at=out.count++;
            out.fds[at]={c.fd(),c.interest(),0};out.slots[at]=i;
            out.generations[at]=slot.generation;
        }
        // Backpressure: do not poll a readable listener while full.
        if(listener_>=0&&count_<Capacity&&free_slot()){
            const auto at=out.count++;
            out.fds[at]={listener_,POLLIN,0};out.slots[at]=Capacity;
        }
        return out;
    }
    // Consume a captured round after successful poll. Owner handles
    // control events first. If a round is skipped, a fresh prepare()
    // still exposes all expired deadlines; no deadline is extended.
    template<std::size_t CatalogCapacity=160>
    void dispatch(const Round& round,Time now,bool allow_anonymous,
        ActiveApiTokenLookup lookup,void* token_context,
        ApiReadRight right,void* rights_context,
        std::span<const ActiveBotView> active,
        std::span<const OfflineBotTemplateView> templates) noexcept
    {
        if(closed_||round.count>round.fds.size())return;
        for(std::size_t n=0;n<round.count;++n){
            const auto i=round.slots[n];
            if(i==Capacity){
                if(listener_>=0&&round.fds[n].fd==listener_){
                    if(round.fds[n].revents&(POLLERR|POLLHUP|POLLNVAL)){
                        (void)::close(listener_);listener_=-1;
                    }else if(round.fds[n].revents&POLLIN)accept_one(now);
                }
                continue;
            }
            if(i>=Capacity)continue;
            auto& slot=slots_[i];
            if(!slot.connection||slot.generation!=round.generations[n]||
                slot.connection->fd()!=round.fds[n].fd)continue;
            slot.connection->template step<CatalogCapacity>(now,round.fds[n].revents,
                allow_anonymous,lookup,token_context,right,rights_context,active,templates);
            if(slot.connection->phase()==Connection::Phase::closed){
                slot.connection.reset();--count_;
            }
        }
    }
    void shutdown() noexcept
    {
        closed_=true;
        if(listener_>=0){(void)::close(listener_);listener_=-1;}
        for(auto& slot:slots_)slot.connection.reset();
        count_=0;
    }
private:
    struct Slot {
        std::optional<Connection> connection{};
        std::uint64_t generation=0;
    };
    [[nodiscard]] std::optional<std::size_t> free_slot() const noexcept
    {
        for(std::size_t i=0;i<Capacity;++i)
            if(!slots_[i].connection&&slots_[i].generation!=
                std::numeric_limits<std::uint64_t>::max())return i;
        return std::nullopt;
    }
    void accept_one(Time now) noexcept
    {
        const auto index=free_slot();
        if(!index||now>Time::max()-lifetime_)return;
        const int fd=accept4(listener_,nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC);
        if(fd<0)return;
        struct ucred peer{};socklen_t len=sizeof(peer);
        if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&len)!=0||
            len!=sizeof(peer)||peer.uid!=allowed_uid_){
            (void)::close(fd);return;
        }
        auto& slot=slots_[*index];
        slot.connection.emplace();
        if(!slot.connection->adopt(fd,now,now+lifetime_,true)){
            slot.connection.reset();(void)::close(fd);return;
        }
        ++slot.generation;++count_;
    }
    std::array<Slot,Capacity> slots_{};
    std::size_t count_=0;
    int listener_=-1;
    uid_t allowed_uid_{};
    Duration lifetime_{};
    bool closed_=false;
};
} // namespace mssv::ts
#endif
