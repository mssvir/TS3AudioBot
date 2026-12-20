// Licensed under the Open Software License v. 3.0.
// Experimental local read-only service. Never deploy as port 10000.
#include "mssv/native_service_poll.h"
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <sys/signalfd.h>
#include <sys/stat.h>

namespace {
using namespace mssv::ts;
struct Fd {
    int value=-1;
    ~Fd(){if(value>=0)(void)::close(value);}
};
// Startup inputs are passed as already opened, owner-private regular
// files. Read at offset zero without depending on the launcher's offset.
std::optional<std::size_t> read_startup_file(int fd,std::span<char> buffer) noexcept
{
    struct stat st{};
    const int flags=fcntl(fd,F_GETFL);
    if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||fstat(fd,&st)!=0||
        !S_ISREG(st.st_mode)||st.st_uid!=geteuid()||(st.st_mode&0077)||
        st.st_size<0||static_cast<std::uintmax_t>(st.st_size)>=buffer.size())return {};
    ssize_t length;
    do {length=pread(fd,buffer.data(),buffer.size(),0);} while(length<0&&errno==EINTR);
    if(length!=st.st_size)return {};
    return static_cast<std::size_t>(length);
}
struct Credential {
    std::array<char,386> bytes{};
    std::string_view uid,token;
    bool read_templates=false;
    ~Credential(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    bool load(int fd) noexcept
    {
        const auto length=read_startup_file(fd,bytes);
        if(!length||*length<3)return false;
        std::string_view value(bytes.data(),*length);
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
        if(principal.status!=ApiAuthStatus::authenticated||principal.user()!=c.uid)return false;
        if(scope.kind==ApiReadScope::Kind::active)return false;
        if(command=="cmd.bot.list"&&scope.kind==ApiReadScope::Kind::global)return true;
        return c.read_templates&&(command=="cmd.bot.list"||command=="cmd.bot.info.template");
    }
};
struct OfflineTemplates {
    static constexpr std::size_t capacity=32;
    // One row per template, with an optional tab-separated display server.
    // This startup snapshot contains metadata only. It never supplies a
    // connection address or any credentials.
    std::array<char,capacity*(128+1+256+1)+1> bytes{};
    std::array<OfflineBotTemplateView,capacity> entries{};
    std::size_t count=0;
    bool load(int fd) noexcept
    {
        const auto length=read_startup_file(fd,bytes);
        if(!length)return false;
        std::string_view remaining(bytes.data(),*length);
        while(!remaining.empty()){
            if(count==capacity)return false;
            const auto newline=remaining.find('\n');
            const auto row=remaining.substr(0,newline);
            const auto tab=row.find('\t');
            auto& entry=entries[count++];
            entry.name=row.substr(0,tab);
            if(tab!=std::string_view::npos){
                const auto server=row.substr(tab+1);
                if(server.empty())return false;
                entry.server=server;
            }
            if(newline==std::string_view::npos)break;
            remaining.remove_prefix(newline+1);
        }
        return project_bot_catalog<capacity>({},view()).status==BotCatalogStatus::ready;
    }
    [[nodiscard]] std::span<const OfflineBotTemplateView> view() const noexcept
    {return std::span{entries}.first(count);}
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
int run(int listen_fd,int credential_fd,int templates_fd)
{
    Fd listener{listen_fd},secret{credential_fd},configuration{templates_fd};
    Credential credentials;
    if(!credentials.load(secret.value))return 2;
    (void)::close(secret.value);secret.value=-1;
    OfflineTemplates templates;
    if(configuration.value>=0){
        if(!templates.load(configuration.value)){
            std::fputs("Invalid local daemon template metadata\n",stderr);
            return 2;
        }
        (void)::close(configuration.value);configuration.value=-1;
        credentials.read_templates=true;
    }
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
            Credential::right,&credentials,std::span{snapshot.items}.first(snapshot.count),templates.view())){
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
        std::puts("Experimental read-only local daemon: --listener-fd FD --credential-fd FD [--templates-fd FD]");
        return 0;
    }
    int listener=-1,credential=-1,templates=-1;
    if((argc!=5&&argc!=7)||std::string_view(argv[1])!="--listener-fd"||
        std::string_view(argv[3])!="--credential-fd"||
        !parse_fd(argv[2],listener)||!parse_fd(argv[4],credential)||listener==credential||
        (argc==7&&(std::string_view(argv[5])!="--templates-fd"||
            !parse_fd(argv[6],templates)||templates==listener||templates==credential))){
        std::fputs("Invalid local daemon arguments\n",stderr);return 2;
    }
    try{return run(listener,credential,templates);}
    catch(...){std::fputs("Local daemon initialization failed\n",stderr);return 3;}
}
