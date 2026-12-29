// Licensed under OSL-3.0. Offline kernel confinement / isolated proxy fixture.
#include "native_ytdl_sandbox_linux.h"
#include <cassert>
#include <cstring>
#include <fcntl.h>
#include <net/if.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>

using namespace mssv;
using namespace mssv::ytdl_sandbox_detail;
using namespace std::chrono_literals;

namespace {
constexpr std::string_view synthetic_ip="93.184.216.34"; // assigned only inside an isolated test namespace
constexpr std::string_view target="CONNECT www.youtube.com:443 HTTP/1.1\r\nHost: www.youtube.com:443\r\n\r\n";
constexpr std::string_view synthetic_cookie="# Netscape HTTP Cookie File\n#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t4102444800\tfixture\tsynthetic\n";

void policy(){
    std::array<NativeYtdlEgressPin,1> pins{{{"www.youtube.com",std::string(synthetic_ip)}}};
    auto valid=admitted_pins(pins);assert(valid&&connect_target(target,*valid)==synthetic_ip);
    for(auto invalid:{"127.0.0.1","10.0.0.1","169.254.169.254","100.64.0.1","::1","224.0.0.1","192.0.2.1"}){
        auto bad=pins;bad[0].ipv4=invalid;assert(!admitted_pins(bad));
    }
    for(auto invalid:{"CONNECT www.youtube.com:80 HTTP/1.1\r\n\r\n","CONNECT 127.0.0.1:443 HTTP/1.1\r\n\r\n",
        "CONNECT www.youtube.com.evil:443 HTTP/1.1\r\n\r\n","GET http://www.youtube.com/ HTTP/1.1\r\n\r\n",
        "CONNECT www.youtube.com:443 HTTP/1.1\r\n\r\nbody","CONNECT www.youtube.com:443 HTTP/1.1\n\n"})
        assert(!connect_target(invalid,*valid));
    assert(!runtime_read_path("/")&&!runtime_read_path("/etc")&&!runtime_read_path("/home/user")&&
        !runtime_read_path("/proc/self/fd")&&!runtime_read_path("/opt/mssv-ytdl/../secret"));
    NativeYtdlSandboxProfile profile;profile.pins.assign(pins.begin(),pins.end());profile.read_paths={"/dev/null"};
    auto inv=ytdl_backend_detail::metadata_invocation("/usr/bin/true",NativeYtdlOperation::search,"literal query");
    assert(inv);auto args=make_plan(profile,*inv,{});assert(parse_plan(args));
    args.insert(args.begin()+1,"--read=/etc");assert(!parse_plan(args));
    profile.node_runtime="/opt/mssv-ytdl/node";
    assert(!parse_plan(make_plan(profile,*inv,{})));
    profile.executable_dependencies={profile.node_runtime};
    assert(!parse_plan(make_plan(profile,*inv,{})));
    profile.read_paths.push_back(profile.node_runtime);
    auto runtime=parse_plan(make_plan(profile,*inv,{}));assert(runtime);
    auto command=extractor_command(*runtime,12345);
    const auto enabled=std::ranges::find(command,"--js-runtimes");
    assert(enabled!=command.end()&&enabled+1!=command.end()&&*(enabled+1)=="node:/opt/mssv-ytdl/node");
    assert(std::ranges::find(command,"--no-js-runtimes")<enabled&&
        std::ranges::find(command,"--no-remote-components")!=command.end()&&
        std::ranges::find(command,"--no-cookies")!=command.end()&&command.back()==inv->arguments.back());
    profile.node_runtime="/opt/mssv-ytdl/node:evil";assert(!parse_plan(make_plan(profile,*inv,{})));
    assert(youtube_cookie_jar(synthetic_cookie));
    assert(!youtube_cookie_jar("# Netscape HTTP Cookie File\n.example.test\tTRUE\t/\tTRUE\t0\tfixture\tsynthetic\n"));
    assert(!youtube_cookie_jar("# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t0\tfixture\n"));
    assert(!youtube_cookie_jar("# Netscape HTTP Cookie File\n.youtube.com\tFALSE\t/\tTRUE\t0\tfixture\tsynthetic\n"));
    assert(!cookie_source_path("/home/user/cookies.txt")&&!cookie_source_path("/var/lib/mssv-ytdl/../cookies.txt"));
    profile.node_runtime.clear();profile.cookie_file="/var/lib/mssv-ytdl/fixture.txt";
    auto authenticated=parse_plan(make_plan(profile,*inv,{}));assert(authenticated);
    command=extractor_command(*authenticated,12345);
    const auto cookies=std::ranges::find(command,"--cookies");
    assert(cookies!=command.end()&&cookies+1!=command.end()&&*(cookies+1)==cookie_scratch&&
        std::ranges::find(command,profile.cookie_file)==command.end()&&std::ranges::find(command,"--no-cookies-from-browser")!=command.end());
    assert(classify_provider_error("ERROR: [youtube] Sign in to confirm your age") == ytdl_provider_authentication);
    assert(classify_provider_error("ERROR: Video is private") == ytdl_provider_not_found);
    assert(classify_provider_error("ERROR: Requested format not available") == ytdl_provider_no_format);
    assert(classify_provider_error("ERROR: Network timed out") == ytdl_provider_timeout);
    assert(classify_provider_error("ERROR: HTTP error fixture") == ytdl_provider_network);
    assert(classify_provider_error("WARNING: Sign in fixture") == 0);
    profile.upstream_proxy_port=10809;
    auto routed=parse_plan(make_plan(profile,*inv,{}));assert(routed&&routed->upstream_proxy_port==10809);
    auto invalid_route=make_plan(profile,*inv,{});invalid_route.insert(invalid_route.begin()+1,"--upstream-proxy-port=80");
    assert(!parse_plan(invalid_route));
    assert(upstream_connect_request(synthetic_ip)=="CONNECT 93.184.216.34:443 HTTP/1.1\r\nHost: 93.184.216.34:443\r\n\r\n");
    assert(!upstream_connect_request("127.0.0.1"));
    assert(upstream_connect_accepted("HTTP/1.1 200 Connection established\r\nContent-Length: 0\r\n\r\n"));
    assert(!upstream_connect_accepted("HTTP/1.1 407 Proxy Authentication Required\r\n\r\n"));
    assert(!upstream_connect_accepted("HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n"));
}

int diagnostic_result(int exit_code,std::string_view message){
    int pair[2]{};assert(pipe2(pair,O_CLOEXEC)==0);
    Fd input(pair[0]),output(pair[1]);
    assert(fcntl(input.get(),F_SETFL,O_NONBLOCK)==0);
    const auto child=fork();assert(child>=0);
    if(!child){
        input.reset();
        for(std::size_t offset=0;offset<message.size();){
            const auto written=write(output.get(),message.data()+offset,std::min<std::size_t>(7,message.size()-offset));
            if(written<0&&errno==EINTR)continue;
            if(written<=0)_exit(1);
            offset+=static_cast<std::size_t>(written);
        }
        output.reset();_exit(exit_code);
    }
    output.reset();
    return serve_connect_proxy(-1,{},child,Clock::now()+3s,input.get());
}

void timeouts(int fd){
    timeval wait{3,0};assert(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait)==0);
    assert(setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait)==0);
}
void write_all(int fd,std::string_view bytes){
    while(!bytes.empty()){
        auto n=send(fd,bytes.data(),bytes.size(),MSG_NOSIGNAL);
        if(n<0&&errno==EINTR)continue;
        assert(n>0);bytes.remove_prefix(static_cast<std::size_t>(n));
    }
}
std::string read_exact(int fd,std::size_t expected){
    std::string out(expected,'\0');std::size_t offset=0;
    while(offset<expected){
        auto n=recv(fd,out.data()+offset,expected-offset,0);
        if(n<0&&errno==EINTR)continue;
        assert(n>0);offset+=static_cast<std::size_t>(n);
    }
    return out;
}
int wait_child(pid_t child){
    int status=0;pid_t done;do{done=waitpid(child,&status,0);}while(done<0&&errno==EINTR);
    assert(done==child&&WIFEXITED(status));return WEXITSTATUS(status);
}

// Test-only origin: assign an approved public-looking address to loopback
// AFTER the outer test namespace is created. There is no host route, DNS or
// live Internet connection in either namespace.
Fd local_origin(){
    std::uint16_t port=0;auto activate=loopback_listener(port);assert(activate);activate.reset();
    Fd fd(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0));assert(fd);
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(443);
    assert(inet_pton(AF_INET,std::string(synthetic_ip).c_str(),&address.sin_addr)==1);
    ifreq alias{};std::memcpy(alias.ifr_name,"lo:fixture",11);std::memcpy(&alias.ifr_addr,&address,sizeof address);
    assert(ioctl(fd.get(),SIOCSIFADDR,&alias)==0);
    assert(bind(fd.get(),reinterpret_cast<const sockaddr*>(&address),sizeof address)==0&&listen(fd.get(),1)==0);
    timeouts(fd.get());return fd;
}

void denied_capabilities(){
    Fd local(socket(AF_UNIX,SOCK_STREAM,0));assert(!local&&errno==EPERM);
    Fd ipv6(socket(AF_INET6,SOCK_STREAM,0));assert(!ipv6&&errno==EPERM);
    Fd udp(socket(AF_INET,SOCK_DGRAM,0));assert(!udp&&errno==EPERM);
    Fd private_file(open("/etc/passwd",O_RDONLY|O_CLOEXEC));assert(!private_file&&errno==EACCES);
    Fd writable(open("/dev/null",O_WRONLY|O_CLOEXEC));assert(!writable&&errno==EACCES);
    Fd permitted(open("/dev/null",O_RDONLY|O_CLOEXEC));assert(permitted);
    Fd listing(open("/usr/lib",O_RDONLY|O_DIRECTORY|O_CLOEXEC));assert(listing);
    Fd unpinned(open("/usr/lib/os-release",O_RDONLY|O_CLOEXEC));assert(!unpinned&&errno==EACCES);
    assert(unshare(CLONE_NEWNET)==-1&&errno==EPERM);
    assert(setsid()==-1&&errno==EPERM);
}

void extractor_test(std::uint16_t port,std::vector<Rule>& rules){
    assert(mount_private_proc());
    auto cookie=private_cookie_jar(synthetic_cookie);assert(cookie);
    rules.push_back(std::move(*cookie));
    assert(restrict_extractor(rules,true)&&close_extra_descriptors());
    denied_capabilities();
    Fd copy(open(cookie_scratch.data(),O_RDWR|O_CLOEXEC));assert(copy);
    std::string cookie_bytes(synthetic_cookie.size(),'\0');
    assert(read(copy.get(),cookie_bytes.data(),cookie_bytes.size())==static_cast<ssize_t>(cookie_bytes.size())&&cookie_bytes==synthetic_cookie);
    assert(ftruncate(copy.get(),0)==0&&write(copy.get(),"fixture",7)==7);copy.reset();
    Fd other(open("/tmp/unapproved",O_CREAT|O_WRONLY|O_CLOEXEC,0600));assert(!other&&errno==EACCES);
    // Both namespaces and irreversible restrictions are inherited by fork.
    const auto descendant=fork();assert(descendant>=0);
    if(!descendant){denied_capabilities();_exit(0);}
    assert(wait_child(descendant)==0);
    Fd direct(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0));assert(direct);
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(443);
    assert(inet_pton(AF_INET,std::string(synthetic_ip).c_str(),&address.sin_addr)==1);
    assert(connect(direct.get(),reinterpret_cast<const sockaddr*>(&address),sizeof address)<0&&errno==ENETUNREACH);
    direct.reset();
    Fd client(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0));assert(client);timeouts(client.get());
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(port);
    assert(connect(client.get(),reinterpret_cast<const sockaddr*>(&address),sizeof address)==0);
    write_all(client.get(),target);
    assert(read_exact(client.get(),39)=="HTTP/1.1 200 Connection Established\r\n\r\n");
    write_all(client.get(),"ping");assert(read_exact(client.get(),4)=="pong");
}

void isolated_fixture(std::vector<Rule>& rules,bool proxy_route=false){
    std::uint16_t proxy_port=0;
    auto origin=proxy_route?loopback_listener(proxy_port):local_origin();assert(origin);
    if(proxy_route){const auto flags=fcntl(origin.get(),F_GETFL);assert(flags>=0&&fcntl(origin.get(),F_SETFL,flags&~O_NONBLOCK)==0);}
    const auto source=fork();assert(source>=0);
    if(!source){
        Fd peer(accept4(origin.get(),nullptr,nullptr,SOCK_CLOEXEC));assert(peer);timeouts(peer.get());
        if(proxy_route){
            const auto request=upstream_connect_request(synthetic_ip);assert(request);
            assert(read_exact(peer.get(),request->size())==*request);
            write_all(peer.get(),"HTTP/1.1 200 Connection Established\r\nContent-Length: 0\r\n\r\n");
        }
        assert(read_exact(peer.get(),4)=="ping");write_all(peer.get(),"pong");_exit(0);
    }
    origin.reset();int channels[2]{};assert(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,channels)==0);
    Fd parent(channels[0]),child_end(channels[1]);
    const auto bootstrap=fork();assert(bootstrap>=0);
    if(!bootstrap){
        parent.reset();assert(isolate_namespaces());std::uint16_t port=0;auto listener=loopback_listener(port);
        assert(listener&&send_listener(child_end.get(),listener.get()));listener.reset();child_end.reset();
        const auto init=fork();assert(init>=0);
        if(!init){extractor_test(port,rules);_exit(0);}
        _exit(wait_child(init));
    }
    child_end.reset();const auto deadline=Clock::now()+8s;auto listener=receive_listener(parent.get(),deadline);
    assert(listener);parent.reset();
    Pins pins{{"www.youtube.com",std::string(synthetic_ip)}};
    assert(serve_connect_proxy(listener.get(),pins,bootstrap,deadline,-1,proxy_port)==0);assert(wait_child(source)==0);
}
}

int main(){
    policy();
    assert(diagnostic_result(ytdl_sandbox_failed,"ERROR: [youtube] Sign in, fixture secret=synthetic\n")==ytdl_provider_authentication);
    assert(diagnostic_result(ytdl_sandbox_failed,"ERROR: private video\nERROR: request TIMED OUT")==ytdl_provider_timeout);
    assert(diagnostic_result(ytdl_sandbox_failed,"WARNING: sign in\nERROR: unknown fixture secret=synthetic\n")==ytdl_sandbox_failed);
    assert(diagnostic_result(0,"ERROR: sign in\n")==0);
    if(getuid()==0)return 77; // qualification must use an authorized non-root runner
    Plan plan;
    plan.program="/usr/bin/true";
    plan.reads={"/dev/null","/usr/lib"};
    struct stat program_status{};
    assert(lstat(plan.program.c_str(),&program_status)==0);
    if(S_ISLNK(program_status.st_mode)){
        // Some coreutils packages install true as a symlink. Verify that
        // admission rejects it, then use a regular ELF for the sandbox test.
        assert(!runtime_rules(plan));
        plan.program="/usr/bin/dash";
    }
    auto rules=runtime_rules(plan);assert(rules);
    const auto outer=fork();assert(outer>=0);
    if(!outer){
        if(!isolate_namespaces())_exit(77); // kernel configuration does not permit rootless namespaces
        const auto init=fork();assert(init>=0);
        if(!init){assert(mount_private_proc());isolated_fixture(*rules);isolated_fixture(*rules,true);_exit(0);}
        _exit(wait_child(init));
    }
    return wait_child(outer);
}
