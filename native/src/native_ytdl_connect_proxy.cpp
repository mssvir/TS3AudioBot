// Licensed under OSL-3.0. Bounded CONNECT proxy for a private namespace.
#include "native_ytdl_sandbox_linux.h"
#include <array>
#include <csignal>
#include <cstring>
#include <openssl/crypto.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>

namespace mssv::ytdl_sandbox_detail {
namespace {
constexpr std::size_t concurrent=8,max_attempts=64,max_proxy_bytes=32*1024*1024;
constexpr std::string_view established="HTTP/1.1 200 Connection Established\r\n\r\n";

bool retry_io() noexcept {return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;}

struct ProviderDiagnostics {
    static constexpr std::size_t max_bytes=64*1024;
    std::array<char,4096> line{};
    std::size_t length=0,total=0;
    bool oversize=false;
    int category=0;
    ~ProviderDiagnostics(){OPENSSL_cleanse(line.data(),line.size());}
    void finish_line() noexcept {
        if(!oversize){
            const auto code=classify_provider_error({line.data(),length});
            if(code&&(!category||code<category))category=code;
        }
        OPENSSL_cleanse(line.data(),length);length=0;oversize=false;
    }
    bool drain(int fd,unsigned reads) noexcept {
        if(fd<0)return true;
        std::array<char,4096> buffer{};
        for(unsigned i=0;i<reads;++i){
            const auto n=read(fd,buffer.data(),buffer.size());
            if(n<0){if(errno==EINTR)continue;return errno==EAGAIN||errno==EWOULDBLOCK;}
            if(n==0){finish_line();return true;}
            const auto count=static_cast<std::size_t>(n);
            if(count>max_bytes-total){OPENSSL_cleanse(buffer.data(),buffer.size());return false;}
            total+=count;
            for(std::size_t j=0;j<count;++j){
                const char ch=buffer[j];
                if(ch=='\n'){finish_line();continue;}
                if(length==line.size())oversize=true;
                if(!oversize)line[length++]=ch;
            }
            OPENSSL_cleanse(buffer.data(),count);
        }
        return true;
    }
};

struct Buffer {
    std::array<char,16384> storage{};
    std::size_t begin=0,end=0;
    bool eof=false,shutdown_sent=false;
    [[nodiscard]] bool empty()const noexcept{return begin==end;}
    bool input(int fd,std::size_t& budget) noexcept {
        if(!empty()||eof)return true;
        if(!budget)return false;
        const auto n=recv(fd,storage.data(),std::min(storage.size(),budget),0);
        if(n<0)return retry_io();
        if(n==0){eof=true;return true;}
        begin=0;end=static_cast<std::size_t>(n);budget-=end;return true;
    }
    bool output(int fd) noexcept {
        if(!empty()){
            const auto n=send(fd,storage.data()+begin,end-begin,MSG_NOSIGNAL);
            if(n<0)return retry_io();
            if(n==0)return false;
            begin+=static_cast<std::size_t>(n);
        }
        if(empty()&&eof&&!shutdown_sent){
            if(shutdown(fd,SHUT_WR)!=0&&errno!=ENOTCONN)return false;
            shutdown_sent=true;
        }
        return true;
    }
};

enum class Phase {header,connecting,proxy_request,proxy_response,reply,relay};
struct Tunnel {
    Fd client{},upstream{};
    Phase phase=Phase::header;
    std::array<char,8192> header{};
    std::size_t header_size=0,reply_sent=0;
    std::string proxy_request;
    std::size_t proxy_sent=0;
    Buffer to_server,to_client;
    [[nodiscard]] short client_events()const noexcept {
        if(!client)return 0;
        if(phase==Phase::header)return POLLIN;
        if(phase==Phase::reply)return POLLOUT;
        if(phase!=Phase::relay)return 0;
        return static_cast<short>((!to_server.eof&&to_server.empty()?POLLIN:0)|(!to_client.empty()?POLLOUT:0));
    }
    [[nodiscard]] short upstream_events()const noexcept {
        if(!upstream)return 0;
        if(phase==Phase::connecting||phase==Phase::proxy_request)return POLLOUT;
        if(phase==Phase::proxy_response)return POLLIN;
        if(phase!=Phase::relay)return 0;
        return static_cast<short>((!to_client.eof&&to_client.empty()?POLLIN:0)|(!to_server.empty()?POLLOUT:0));
    }

    bool open_target(const Pins& pins,std::uint16_t proxy_port) {
        const auto request=std::string_view(header.data(),header_size);
        auto ip=connect_target(request,pins);if(!ip||!native_public_ipv4(*ip))return false;
        sockaddr_in remote{};remote.sin_family=AF_INET;remote.sin_port=htons(443);
        if(inet_pton(AF_INET,ip->c_str(),&remote.sin_addr)!=1)return false;
        if(proxy_port){
            auto next=upstream_connect_request(*ip);if(!next)return false;
            proxy_request=std::move(*next);
            remote.sin_addr.s_addr=htonl(INADDR_LOOPBACK);remote.sin_port=htons(proxy_port);
        }
        // This socket is created by the broker after it receives the
        // listener. The broker never enters the child network namespace.
        upstream=Fd(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0));if(!upstream)return false;
        const auto result=connect(upstream.get(),reinterpret_cast<const sockaddr*>(&remote),sizeof remote);
        if(result==0){phase=proxy_request.empty()?Phase::reply:Phase::proxy_request;return true;}
        if(errno!=EINPROGRESS)return false;
        phase=Phase::connecting;return true;
    }

    bool receive_header(const Pins& pins,std::size_t& budget,std::uint16_t proxy_port){
        if(header_size==header.size()||!budget)return false;
        const auto n=recv(client.get(),header.data()+header_size,std::min(header.size()-header_size,budget),0);
        if(n<0)return retry_io();
        if(n==0)return false;
        header_size+=static_cast<std::size_t>(n);budget-=static_cast<std::size_t>(n);
        const auto value=std::string_view(header.data(),header_size);
        const auto end=value.find("\r\n\r\n");
        if(end!=value.npos)return end+4==value.size()&&open_target(pins,proxy_port);
        return header_size<header.size();
    }

    bool step(short from_client,short from_upstream,const Pins& pins,std::size_t& budget,std::uint16_t proxy_port){
        if((from_client|from_upstream)&POLLNVAL)return false;
        if(phase==Phase::header)return !(from_client&POLLERR)&&
            (!(from_client&(POLLIN|POLLHUP))||receive_header(pins,budget,proxy_port));
        if(from_client&(POLLERR|POLLHUP)){
            if(phase!=Phase::relay)return false;
        }
        if(phase==Phase::connecting){
            if(!(from_upstream&(POLLOUT|POLLERR|POLLHUP)))return true;
            int status=0;socklen_t size=sizeof status;
            if(getsockopt(upstream.get(),SOL_SOCKET,SO_ERROR,&status,&size)!=0||status!=0)return false;
            phase=proxy_request.empty()?Phase::reply:Phase::proxy_request;return true;
        }
        if(from_upstream&POLLERR)return false;
        if(phase==Phase::proxy_request){
            if(from_upstream&POLLHUP)return false;
            if(!(from_upstream&POLLOUT))return true;
            const auto sent=send(upstream.get(),proxy_request.data()+proxy_sent,proxy_request.size()-proxy_sent,MSG_NOSIGNAL);
            if(sent<0)return retry_io();
            if(sent==0)return false;
            proxy_sent+=static_cast<std::size_t>(sent);
            if(proxy_sent==proxy_request.size()){header_size=0;phase=Phase::proxy_response;}
            return true;
        }
        if(phase==Phase::proxy_response){
            if(!(from_upstream&(POLLIN|POLLHUP)))return true;
            if(header_size==header.size()||!budget)return false;
            const auto n=recv(upstream.get(),header.data()+header_size,std::min(header.size()-header_size,budget),0);
            if(n<0)return retry_io();
            if(n==0)return false;
            header_size+=static_cast<std::size_t>(n);budget-=static_cast<std::size_t>(n);
            const std::string_view value(header.data(),header_size);
            const auto end=value.find("\r\n\r\n");
            if(end==value.npos)return header_size<header.size();
            if(end+4!=value.size()||!upstream_connect_accepted(value))return false;
            phase=Phase::reply;return true;
        }
        if(phase==Phase::reply){
            if(from_upstream&POLLHUP)return false;
            if(!(from_client&POLLOUT))return true;
            const auto n=send(client.get(),established.data()+reply_sent,established.size()-reply_sent,MSG_NOSIGNAL);
            if(n<0)return retry_io();
            if(n==0)return false;
            reply_sent+=static_cast<std::size_t>(n);
            if(reply_sent==established.size())phase=Phase::relay;
            return true;
        }
        if((from_client|from_upstream)&POLLERR)return false;
        if((from_client&(POLLIN|POLLHUP))&&!to_server.input(client.get(),budget))return false;
        if((from_upstream&(POLLIN|POLLHUP))&&!to_client.input(upstream.get(),budget))return false;
        if(((from_upstream&POLLOUT)||(to_server.empty()&&to_server.eof))&&!to_server.output(upstream.get()))return false;
        if(((from_client&POLLOUT)||(to_client.empty()&&to_client.eof))&&!to_client.output(client.get()))return false;
        return !(to_server.eof&&to_server.empty()&&to_client.eof&&to_client.empty());
    }
};

int child_result(int status) noexcept {
    if(!WIFEXITED(status))return ytdl_sandbox_failed;
    const auto code=WEXITSTATUS(status);
    if(code==0||code==ytdl_sandbox_unavailable||code==ytdl_sandbox_denied||code==ytdl_sandbox_timeout||
        code==ytdl_sandbox_credentials)return code;
    return ytdl_sandbox_failed;
}
}

int serve_connect_proxy(int listener,const Pins& pins,pid_t child,Clock::time_point deadline,int diagnostics,
    std::uint16_t upstream_proxy_port) noexcept {
    std::array<Tunnel,concurrent> tunnels{};
    ProviderDiagnostics provider;
    std::size_t attempts=0,budget=max_proxy_bytes;
    try{
        for(;;){
            int status=0;const auto exited=waitpid(child,&status,WNOHANG);
            if(exited==child){
                if(!provider.drain(diagnostics,17))return ytdl_sandbox_denied;
                provider.finish_line();
                const auto code=child_result(status);
                return code==ytdl_sandbox_failed&&provider.category?provider.category:code;
            }
            if(exited<0&&errno!=EINTR)return ytdl_sandbox_failed;
            if(Clock::now()>=deadline)return ytdl_sandbox_timeout;
            if(!budget)return ytdl_sandbox_denied;
            if(!provider.drain(diagnostics,4))return ytdl_sandbox_denied;
            const auto free=std::find_if(tunnels.begin(),tunnels.end(),[](const auto& t){return !t.client;});
            std::array<pollfd,1+2*concurrent> pollset{};
            // Disable accepts under backpressure, while retaining the fixed
            // listen backlog in the isolated namespace.
            pollset[0]={free!=tunnels.end()?listener:-1,POLLIN,0};
            for(std::size_t i=0;i<tunnels.size();++i){
                const auto& t=tunnels[i];auto ce=t.client_events(),ue=t.upstream_events();
                pollset[1+2*i]={ce?t.client.get():-1,ce,0};pollset[2+2*i]={ue?t.upstream.get():-1,ue,0};
            }
            const auto ready=poll(pollset.data(),pollset.size(),20);
            if(ready<0&&errno==EINTR)continue;
            if(ready<0||(pollset[0].revents&(POLLERR|POLLHUP|POLLNVAL)))return ytdl_sandbox_failed;
            for(std::size_t i=0;i<tunnels.size();++i){
                auto& t=tunnels[i];
                if(t.client&&!t.step(pollset[1+2*i].revents,pollset[2+2*i].revents,pins,budget,upstream_proxy_port))t=Tunnel{};
            }
            if(pollset[0].revents&POLLIN){
                if(attempts==max_attempts)return ytdl_sandbox_denied;
                const auto available=std::find_if(tunnels.begin(),tunnels.end(),[](const auto& t){return !t.client;});
                if(available==tunnels.end())continue;
                Fd fd(accept4(listener,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK));
                if(!fd){if(retry_io())continue;return ytdl_sandbox_failed;}
                ++attempts;available->client=std::move(fd);
            }
        }
    }catch(...){return ytdl_sandbox_failed;}
}
}
