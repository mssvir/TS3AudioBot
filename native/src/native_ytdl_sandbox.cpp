// Licensed under OSL-3.0. Trusted rootless sandbox entrypoint for yt-dlp.
// It is launched as the leader of the existing quiet restricted session.
#include "native_ytdl_sandbox_linux.h"
#include "mssv/native_ytdl_trusted_launch.h"
#include <csignal>
#include <cstring>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace mssv;
using namespace mssv::ytdl_sandbox_detail;

namespace {
[[noreturn]] void extractor(const Plan& plan,std::vector<Rule>& rules,std::uint16_t port,Fd credential,Fd diagnostics){
    try{
        auto command=extractor_command(plan,port);
        std::vector<char*> argv;argv.reserve(command.size()+1);
        for(auto& argument:command)argv.push_back(argument.data());
        argv.push_back(nullptr);
        std::vector<std::string> environment{"PATH=/usr/bin:/bin","HOME=/nonexistent","LANG=C.UTF-8",
            "LC_ALL=C.UTF-8","XDG_CONFIG_HOME=/nonexistent","XDG_CACHE_HOME=/nonexistent",
            "XDG_DATA_HOME=/nonexistent","PYTHONNOUSERSITE=1","PYTHONDONTWRITEBYTECODE=1","PYTHONSAFEPATH=1"};
        std::vector<char*> envp;envp.reserve(environment.size()+1);
        for(auto& entry:environment)envp.push_back(entry.data());
        envp.push_back(nullptr);
        // PID 1's exit kills all remaining processes in this private PID
        // namespace. No host network socket, control fd or runtime-rule fd
        // survives exec. A confinement setup error is never a fallback.
        if(prctl(PR_SET_PDEATHSIG,SIGKILL,0L,0L,0L)!=0||!mount_private_proc())_exit(ytdl_sandbox_unavailable);
        if(!plan.cookie_file.empty()){
            auto cookie=private_cookie_copy(std::move(credential));
            if(!cookie)_exit(ytdl_sandbox_credentials);
            rules.push_back(std::move(*cookie));
        }
        if(!diagnostics||dup2(diagnostics.get(),STDERR_FILENO)<0)_exit(ytdl_sandbox_unavailable);
        diagnostics.reset();
        if(!restrict_extractor(rules,!plan.cookie_file.empty())||!close_extra_descriptors())
            _exit(ytdl_sandbox_unavailable);
        execve(command.front().c_str(),argv.data(),envp.data());
    }catch(...){}
    _exit(ytdl_sandbox_unavailable);
}

[[noreturn]] void bootstrap(const Plan& plan,std::vector<Rule>& rules,Fd channel,pid_t broker,Fd credential,Fd diagnostics){
    if(prctl(PR_SET_PDEATHSIG,SIGKILL,0L,0L,0L)!=0||getppid()!=broker||!isolate_namespaces())
        _exit(ytdl_sandbox_unavailable);
    if(prctl(PR_SET_PDEATHSIG,SIGKILL,0L,0L,0L)!=0||getppid()!=broker)_exit(ytdl_sandbox_unavailable);
    std::uint16_t port=0;auto listener=loopback_listener(port);
    if(!listener||!send_listener(channel.get(),listener.get()))_exit(ytdl_sandbox_unavailable);
    listener.reset();channel.reset();
    // unshare(CLONE_NEWPID) places the first child, not this bootstrap, in
    // the new PID namespace. It inherits the fresh network/user namespaces.
    const auto init=fork();
    if(init<0)_exit(ytdl_sandbox_unavailable);
    if(init==0)extractor(plan,rules,port,std::move(credential),std::move(diagnostics));
    credential.reset();diagnostics.reset();
    int status=0;pid_t done;
    do {done=waitpid(init,&status,0);}while(done<0&&errno==EINTR);
    if(done!=init||!WIFEXITED(status))_exit(ytdl_sandbox_failed);
    const auto code=WEXITSTATUS(status);
    _exit(code==0||code==ytdl_sandbox_unavailable||code==ytdl_sandbox_credentials?code:ytdl_sandbox_failed);
}

void stop_bootstrap(pid_t child) noexcept {
    int status=0;pid_t done;
    do {done=waitpid(child,&status,WNOHANG);}while(done<0&&errno==EINTR);
    if(done!=0)return; // reaped already, so never signal a reused PID
    (void)kill(child,SIGKILL);
    // The outer process-session supervisor confirms entire group cleanup.
    const auto deadline=Clock::now()+std::chrono::milliseconds{200};
    while(Clock::now()<deadline){
        done=waitpid(child,&status,WNOHANG);
        if(done==child||(done<0&&errno!=EINTR))return;
        (void)poll(nullptr,0,10);
    }
}
}

int main(int argc,char** argv){
    try{
        if(argc<2||argc>257||getuid()==0||geteuid()!=getuid()||getegid()!=getgid()||
            !close_extra_descriptors()||prctl(PR_SET_DUMPABLE,0L,0L,0L,0L)!=0)return ytdl_sandbox_unavailable;
        std::vector<std::string> args;args.reserve(static_cast<std::size_t>(argc-1));
        std::size_t bytes=0;
        for(int i=1;i<argc;++i){
            const auto length=strnlen(argv[i],65536);
            if(length>=65536||bytes+length+1>65536)return ytdl_sandbox_denied;
            bytes+=length+1;args.emplace_back(argv[i],length);
        }
        auto plan=parse_plan(args);if(!plan)return ytdl_sandbox_denied;
        auto rules=runtime_rules(*plan);if(!rules)return ytdl_sandbox_denied;
        Fd credential;
        if(!plan->cookie_file.empty()){
            credential=ytdl_trust_detail::open_cookie_source(plan->cookie_file);
            if(!credential)return ytdl_sandbox_credentials;
        }
        int diagnostic_pipe[2]{};
        if(pipe2(diagnostic_pipe,O_CLOEXEC)!=0)return ytdl_sandbox_unavailable;
        Fd diagnostic_read(diagnostic_pipe[0]),diagnostic_write(diagnostic_pipe[1]);
        const auto flags=fcntl(diagnostic_read.get(),F_GETFL);
        if(flags<0||fcntl(diagnostic_read.get(),F_SETFL,flags|O_NONBLOCK)!=0)return ytdl_sandbox_unavailable;
        int pair[2]{};
        if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)!=0)return ytdl_sandbox_unavailable;
        Fd parent(pair[0]),child_end(pair[1]);
        const auto broker=getpid();const auto deadline=Clock::now()+std::chrono::seconds{20};
        const auto child=fork();if(child<0)return ytdl_sandbox_unavailable;
        if(child==0){parent.reset();diagnostic_read.reset();bootstrap(*plan,*rules,std::move(child_end),broker,
            std::move(credential),std::move(diagnostic_write));}
        child_end.reset();rules.reset();credential.reset();diagnostic_write.reset();
        auto listener=receive_listener(parent.get(),deadline);parent.reset();
        int result=ytdl_sandbox_unavailable;
        if(listener)result=serve_connect_proxy(listener.get(),plan->pins,child,deadline,diagnostic_read.get(),plan->upstream_proxy_port);
        stop_bootstrap(child);
        return result;
    }catch(...){return ytdl_sandbox_failed;}
}
