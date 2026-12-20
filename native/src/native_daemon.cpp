// Licensed under the Open Software License v. 3.0.
// Experimental local read-only service. Never deploy as port 10000.
#include "mssv/native_service_poll.h"
#include <csignal>
#include <cstdio>
#include <sys/signalfd.h>
#include <sys/stat.h>

namespace {
using namespace mssv::ts;
struct Fd {
    int value=-1;
    ~Fd(){if(value>=0)(void)::close(value);}
};
struct Credential {
    std::array<char,386> bytes{};
    std::string_view uid,token;
    ~Credential(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    bool load(int fd) noexcept
    {
        struct stat st{};
        const int flags=fcntl(fd,F_GETFL);
        if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||fstat(fd,&st)!=0||
            !S_ISREG(st.st_mode)||st.st_uid!=geteuid()||(st.st_mode&0077)||
            st.st_size<3||st.st_size>385)return false;
        const auto n=pread(fd,bytes.data(),bytes.size(),0);
        if(n!=st.st_size)return false;
        std::string_view value(bytes.data(),static_cast<std::size_t>(n));
        if(value.ends_with('\n'))value.remove_suffix(1);
        const auto colon=value.find(':');
        if(colon==std::string_view::npos)return false;
        uid=value.substr(0,colon);token=value.substr(colon+1);
        return api_auth_detail::valid_credential(uid,128)&&
            api_auth_detail::valid_credential(token,256);
    }
    static std::optional<std::string_view> lookup(void* context,std::string_view uid) noexcept
    {
        const auto& c=*static_cast<const Credential*>(context);
        return uid==c.uid?std::optional<std::string_view>{c.token}:std::nullopt;
    }
    static bool right(void* context,const ApiPrincipal& principal,std::string_view command,
        const ApiReadScope& scope) noexcept
    {
        const auto& c=*static_cast<const Credential*>(context);
        // Deliberately only an empty global catalog. No mutation or
        // per-bot grant; this is not the managed rights/token database.
        return principal.status==ApiAuthStatus::authenticated&&principal.user()==c.uid&&
            command=="cmd.bot.list"&&scope.kind==ApiReadScope::Kind::global;
    }
};
bool parse_fd(std::string_view text,int& value) noexcept
{
    const auto r=std::from_chars(text.data(),text.data()+text.size(),value);
    return r.ec==std::errc{}&&r.ptr==text.data()+text.size()&&value>=3;
}
using Queue=ConnectionWorkQueue<8,2,8,2,2>;
using Reactor=mssv::PlaybackReactor<mssv::NativePlaybackSession,8>;
using Http=NativeHttpLocalPool<8,65536>;
struct Runtime {
    Queue::PollSet set{};
    Queue queue{set};
    Reactor reactor{};
    NativeBotRegistry<Queue::PollSet,8> registry{set};
    Http http{};
    NativeServicePoll<Queue,Reactor,Http> poll{http};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
};
int run(int listen_fd,int credential_fd)
{
    Fd listener{listen_fd},secret{credential_fd};
    Credential credentials;
    if(!credentials.load(secret.value))return 2;
    (void)::close(secret.value);secret.value=-1;
    sigset_t mask{};
    if(sigemptyset(&mask)!=0||sigaddset(&mask,SIGINT)!=0||sigaddset(&mask,SIGTERM)!=0||
        sigprocmask(SIG_BLOCK,&mask,nullptr)!=0)return 2;
    Fd control{signalfd(-1,&mask,SFD_NONBLOCK|SFD_CLOEXEC)};
    if(control.value<0)return 2;
    // Inherited listener is deliberately required; no socket path/port
    // creation and no automatic fallback to an Internet address.
    const int flags=fcntl(listener.value,F_GETFD);
    if(flags<0||fcntl(listener.value,F_SETFD,flags|FD_CLOEXEC)!=0)return 2;
    auto runtime=std::make_unique<Runtime>();
    if(runtime->queue.wake_error()||
        !runtime->http.adopt_listener(listener.value,geteuid(),std::chrono::milliseconds{5000}))return 2;
    listener.value=-1;
    std::puts("MSSV_NATIVE_DAEMON_LOCAL_READY");std::fflush(stdout);
    int status=0;
    for(;;){
        const auto now=Http::Time::clock::now();
        const auto ns=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()).count());
        const auto round=runtime->poll.wait(runtime->queue,runtime->reactor,now,ns,1000,3,
            runtime->raw,runtime->scratch,control.value);
        if(round.error){status=3;break;}
        if(round.polled.control_events){
            signalfd_siginfo signal{};
            if(read(control.value,&signal,sizeof(signal))!=static_cast<ssize_t>(sizeof(signal)))status=3;
            break;
        }
        // No real bot creation yet. Unexpected active work is a failure,
        // never silently discarded as if a production runtime were ready.
        if(round.count||round.completed.count){status=3;break;}
        const auto fresh=Http::Time::clock::now();
        const auto snapshot=runtime->registry.list(fresh);
        if(!runtime->poll.finish_http<160>(fresh,false,Credential::lookup,&credentials,
            Credential::right,&credentials,std::span{snapshot.items}.first(snapshot.count),{})){
            status=3;break;
        }
    }
    runtime->registry.close_admission();
    runtime->poll.discard_http();
    runtime->http.shutdown();
    runtime->queue.shutdown();
    if(runtime->queue.collect().count||runtime->queue.outstanding()||runtime->registry.size())status=3;
    if(!status)std::puts("MSSV_NATIVE_DAEMON_LOCAL_STOPPED");
    return status;
}
}
int main(int argc,char** argv)
{
    if(argc==2&&std::string_view(argv[1])=="--help"){
        std::puts("Experimental read-only local daemon: --listener-fd FD --credential-fd FD");
        return 0;
    }
    int listener=-1,credential=-1;
    if(argc!=5||std::string_view(argv[1])!="--listener-fd"||
        std::string_view(argv[3])!="--credential-fd"||
        !parse_fd(argv[2],listener)||!parse_fd(argv[4],credential)||listener==credential){
        std::fputs("Invalid local daemon arguments\n",stderr);return 2;
    }
    try{return run(listener,credential);}
    catch(...){std::fputs("Local daemon initialization failed\n",stderr);return 3;}
}
