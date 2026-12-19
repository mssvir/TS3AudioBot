// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_HTTP_READ_CONNECTION_H
#define MSSV_NATIVE_HTTP_READ_CONNECTION_H
#include "mssv/native_http_read_response.h"
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace mssv::ts {
// The transport adapter accepts only an already authenticated local
// AF_UNIX stream peer (the owner must verify SO_PEERCRED before adoption).
// It cannot bind an Internet listener or infer trust from forwarded headers.
// One request, one response, fixed absolute deadline; no keepalive.
// Owner serializes all operations and retains an exclusive fd lease.
// This seam handles a connected socket, not accept/listen or TLS.
template<std::size_t BodyCapacity=65536>
class NativeHttpReadConnection final {
    static_assert(BodyCapacity>=512&&BodyCapacity<=2*1024*1024);
public:
    using Time=std::chrono::steady_clock::time_point;
    enum class Phase { idle,reading,writing,closed };
    NativeHttpReadConnection()=default;
    NativeHttpReadConnection(const NativeHttpReadConnection&)=delete;
    NativeHttpReadConnection& operator=(const NativeHttpReadConnection&)=delete;
    ~NativeHttpReadConnection(){close();}
    // Transfer ownership only on success. A boolean is an explicit
    // attestation from the trusted owner, not a network credential.
    [[nodiscard]] bool adopt(int fd,Time now,Time deadline,bool verified_local_peer) noexcept
    {
        if(phase_!=Phase::idle||fd<0||!verified_local_peer||deadline<=now)return false;
        int domain=0,type=0; socklen_t len=sizeof(domain);
        if(getsockopt(fd,SOL_SOCKET,SO_DOMAIN,&domain,&len)!=0||domain!=AF_UNIX)return false;
        len=sizeof(type);
        if(getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&len)!=0||type!=SOCK_STREAM)return false;
        sockaddr_storage peer{};len=sizeof(peer);
        if(getpeername(fd,reinterpret_cast<sockaddr*>(&peer),&len)!=0)return false;
        const int flags=fcntl(fd,F_GETFL),descriptor_flags=fcntl(fd,F_GETFD);
        if(flags<0||!(flags&O_NONBLOCK)||descriptor_flags<0||!(descriptor_flags&FD_CLOEXEC))
            return false;
        fd_=fd;deadline_=deadline;phase_=Phase::reading;return true;
    }
    [[nodiscard]] Phase phase() const noexcept {return phase_;}
    [[nodiscard]] int fd() const noexcept {return fd_;}
    [[nodiscard]] short interest() const noexcept
    {return phase_==Phase::reading?POLLIN:phase_==Phase::writing?POLLOUT:0;}
    [[nodiscard]] Time deadline() const noexcept {return deadline_;}
    // Called only for this owner's captured readiness, on the same thread.
    // One bounded recv or send syscall per step. No waiting inside step.
    // Snapshot/token/rights providers are synchronous and must be bounded.
    template<std::size_t CatalogCapacity=160>
    void step(Time now,short revents,bool allow_anonymous,
        ActiveApiTokenLookup lookup,void* token_context,
        ApiReadRight right,void* rights_context,
        std::span<const ActiveBotView> active,
        std::span<const OfflineBotTemplateView> templates) noexcept
    {
        if(phase_!=Phase::reading&&phase_!=Phase::writing)return;
        if(now>=deadline_||(revents&(POLLERR|POLLNVAL))){close();return;}
        if(phase_==Phase::reading){
            if(!(revents&(POLLIN|POLLHUP)))return;
            const auto received=recv(fd_,request_.data()+used_,request_.size()-used_,MSG_DONTWAIT);
            if(received<0){
                if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return;
                close();return;
            }
            if(received==0){close();return;}
            used_+=static_cast<std::size_t>(received);
            const auto request=parse_native_http_read_request({request_.data(),used_});
            if(request.status==HttpReadStatus::incomplete)return;
            BotReadApiResult result{};
            if(request.status==HttpReadStatus::ready)
                result=dispatch_bot_read_api<CatalogCapacity>(request.method,request.target,
                    request.authorization,allow_anonymous,lookup,token_context,right,
                    rights_context,active,templates,body_);
            const auto body=result.status==BotReadApiStatus::ready?
                std::string_view(body_.data(),result.size):std::string_view{};
            const auto wire=write_native_http_read_response(request,result,body,response_);
            OPENSSL_cleanse(request_.data(),request_.size());used_=0;
            OPENSSL_cleanse(body_.data(),body_.size());
            if(wire.status!=HttpWriteStatus::ready){close();return;}
            size_=wire.size;phase_=Phase::writing;
            return;
        }
        if(!(revents&POLLOUT)){
            if(revents&POLLHUP)close();
            return;
        }
        const auto sent=send(fd_,response_.data()+offset_,size_-offset_,MSG_DONTWAIT|MSG_NOSIGNAL);
        if(sent<0){
            if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return;
            close();return;
        }
        if(sent==0){close();return;}
        offset_+=static_cast<std::size_t>(sent);
        if(offset_==size_)close();
    }
    void close() noexcept
    {
        if(fd_>=0){(void)::close(fd_);fd_=-1;}
        OPENSSL_cleanse(request_.data(),request_.size());
        OPENSSL_cleanse(body_.data(),body_.size());
        OPENSSL_cleanse(response_.data(),response_.size());
        used_=size_=offset_=0;phase_=Phase::closed;
    }
private:
    Phase phase_=Phase::idle;
    int fd_=-1;
    Time deadline_{};
    std::size_t used_=0,size_=0,offset_=0;
    std::array<char,native_http_read_limit> request_{};
    std::array<char,BodyCapacity> body_{};
    std::array<char,BodyCapacity+1024> response_{};
};
} // namespace mssv::ts
#endif
