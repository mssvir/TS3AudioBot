// Licensed under OSL-3.0. Linux user/net/PID namespace, Landlock and seccomp.
#include "native_ytdl_sandbox_linux.h"
#include "mssv/native_ytdl_trusted_launch.h"
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <linux/securebits.h>
#include <net/if.h>
#include <poll.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

namespace mssv::ytdl_sandbox_detail {
namespace {
constexpr std::uint64_t read_file=LANDLOCK_ACCESS_FS_READ_FILE;
constexpr std::uint64_t read_dir=LANDLOCK_ACCESS_FS_READ_DIR;
constexpr std::uint64_t execute=LANDLOCK_ACCESS_FS_EXECUTE;

bool add_rule(std::vector<Rule>& rules,const std::string& path,bool exec){
    if(!runtime_read_path(path)||!ytdl_trust_detail::immutable_parents(path))return false;
    Fd fd(open(path.c_str(),O_PATH|O_CLOEXEC|O_NOFOLLOW));
    struct stat status{};
    if(!fd||fstat(fd.get(),&status)!=0||status.st_uid!=0||(status.st_mode&(S_ISUID|S_ISGID)))return false;
    std::uint64_t access=read_file;
    if(S_ISDIR(status.st_mode)){
        if(exec||(status.st_mode&(S_IWGRP|S_IWOTH)))return false;
        // Directory listing is needed for runtime import discovery. Never
        // infer permission to open every file below a declared directory.
        access=read_dir;
    }else if(S_ISREG(status.st_mode)){
        if(status.st_mode&(S_IWGRP|S_IWOTH))return false;
        if(exec){
            Fd image(open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
            struct stat named{};
            if(!image||fstat(image.get(),&named)!=0||!native_pinned_detail::same(status,named)||
                !ytdl_trust_detail::executable_elf(image.get(),named)||!ytdl_trust_detail::no_file_capabilities(image.get()))return false;
            access|=execute;
        }
    }else if(!exec&&S_ISCHR(status.st_mode)&&major(status.st_rdev)==1&&
        ((path=="/dev/null"&&minor(status.st_rdev)==3)||(path=="/dev/urandom"&&minor(status.st_rdev)==9))){
        // The harmless exact device inode may be readable. No writable
        // device or arbitrary directory is admitted by this exception.
    }else return false;
    rules.push_back({std::move(fd),access});return true;
}

bool write_mapping(const char* path,std::string_view contents) noexcept {
    Fd fd(open(path,O_WRONLY|O_CLOEXEC|O_NOFOLLOW));if(!fd)return false;
    ssize_t n;
    do {n=write(fd.get(),contents.data(),contents.size());}while(n<0&&errno==EINTR);
    return n==static_cast<ssize_t>(contents.size());
}

bool drop_privileges() noexcept {
    constexpr unsigned secure=SECBIT_NOROOT|SECBIT_NOROOT_LOCKED|SECBIT_NO_SETUID_FIXUP|
        SECBIT_NO_SETUID_FIXUP_LOCKED|SECBIT_NO_CAP_AMBIENT_RAISE|SECBIT_NO_CAP_AMBIENT_RAISE_LOCKED;
    if(prctl(PR_SET_NO_NEW_PRIVS,1L,0L,0L,0L)!=0||prctl(PR_SET_SECUREBITS,static_cast<unsigned long>(secure),0L,0L,0L)!=0||
        prctl(PR_CAP_AMBIENT,PR_CAP_AMBIENT_CLEAR_ALL,0L,0L,0L)!=0)return false;
    for(unsigned cap=0;cap<64;++cap){
        if(prctl(PR_CAPBSET_DROP,static_cast<unsigned long>(cap),0L,0L,0L)!=0&&errno!=EINVAL)return false;
    }
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3,0};
    std::array<__user_cap_data_struct,2> empty{};
    return syscall(SYS_capset,&header,empty.data())==0;
}

bool landlock(std::span<const Rule> rules) noexcept {
#ifdef LANDLOCK_ACCESS_FS_TRUNCATE
    // ABI 3 is available on Linux 6.1 (Debian 12). Refuse older/disabled
    // Landlock, including kernels lacking the truncate access right.
    if(syscall(SYS_landlock_create_ruleset,nullptr,0,LANDLOCK_CREATE_RULESET_VERSION)<3)return false;
    constexpr std::uint64_t deny=LANDLOCK_ACCESS_FS_EXECUTE|LANDLOCK_ACCESS_FS_WRITE_FILE|
        LANDLOCK_ACCESS_FS_READ_FILE|LANDLOCK_ACCESS_FS_READ_DIR|LANDLOCK_ACCESS_FS_REMOVE_DIR|
        LANDLOCK_ACCESS_FS_REMOVE_FILE|LANDLOCK_ACCESS_FS_MAKE_CHAR|LANDLOCK_ACCESS_FS_MAKE_DIR|
        LANDLOCK_ACCESS_FS_MAKE_REG|LANDLOCK_ACCESS_FS_MAKE_SOCK|LANDLOCK_ACCESS_FS_MAKE_FIFO|
        LANDLOCK_ACCESS_FS_MAKE_BLOCK|LANDLOCK_ACCESS_FS_MAKE_SYM|LANDLOCK_ACCESS_FS_REFER|LANDLOCK_ACCESS_FS_TRUNCATE;
    landlock_ruleset_attr attr{};attr.handled_access_fs=deny;
    Fd ruleset(static_cast<int>(syscall(SYS_landlock_create_ruleset,&attr,sizeof attr,0)));
    if(!ruleset)return false;
    for(const auto& item:rules){
        landlock_path_beneath_attr rule{};rule.allowed_access=item.access;rule.parent_fd=item.fd.get();
        if(syscall(SYS_landlock_add_rule,ruleset.get(),LANDLOCK_RULE_PATH_BENEATH,&rule,0)!=0)return false;
    }
    return syscall(SYS_landlock_restrict_self,ruleset.get(),0)==0;
#else
    (void)rules;return false;
#endif
}

bool seccomp_filter(){
#if defined(__x86_64__)
    constexpr std::uint32_t arch=AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
    constexpr std::uint32_t arch=AUDIT_ARCH_AARCH64;
#else
    return false;
#endif
#if defined(__x86_64__) || defined(__aarch64__)
    constexpr auto denied=SECCOMP_RET_ERRNO|static_cast<unsigned>(EPERM);
    std::vector<sock_filter> code{
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,arch,1,0),BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,nr))};
#if defined(__x86_64__)
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,0x40000000U,0,1));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS)); // reject x32 ABI
#endif
    const auto deny_call=[&](unsigned nr,unsigned result){
        code.push_back(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,nr,0,1));
        code.push_back(BPF_STMT(BPF_RET|BPF_K,result));
    };
    // Protect the private namespaces, process-group cleanup and the broker.
    for(auto nr:{SYS_setns,SYS_unshare,SYS_setsid,SYS_setpgid,SYS_ptrace,SYS_process_vm_readv,
        SYS_process_vm_writev,SYS_socketpair,SYS_bpf,SYS_perf_event_open,SYS_userfaultfd,SYS_keyctl,
        SYS_add_key,SYS_request_key,SYS_mount,SYS_umount2,SYS_pivot_root,SYS_chroot,SYS_open_by_handle_at,
        SYS_name_to_handle_at,SYS_execveat,SYS_memfd_create,SYS_kcmp})deny_call(static_cast<unsigned>(nr),denied);
#ifdef SYS_clone3
    deny_call(SYS_clone3,SECCOMP_RET_ERRNO|static_cast<unsigned>(ENOSYS));
#endif
#ifdef SYS_pidfd_getfd
    deny_call(SYS_pidfd_getfd,denied);
#endif
#ifdef SYS_pidfd_send_signal
    deny_call(SYS_pidfd_send_signal,denied);
#endif
#ifdef SYS_io_uring_setup
    deny_call(SYS_io_uring_setup,denied);deny_call(SYS_io_uring_enter,denied);deny_call(SYS_io_uring_register,denied);
#endif
#ifdef SYS_open_tree
    deny_call(SYS_open_tree,denied);deny_call(SYS_move_mount,denied);deny_call(SYS_fsopen,denied);deny_call(SYS_fsconfig,denied);
    deny_call(SYS_fsmount,denied);deny_call(SYS_fspick,denied);
#endif
#ifdef SYS_mount_setattr
    deny_call(SYS_mount_setattr,denied);
#endif
    // socket(AF_INET, SOCK_STREAM|flags, ...) only. No AF_UNIX pathname
    // sockets, AF_PACKET, IPv6, UDP or netlink to bypass the namespace.
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_socket,0,8));
    code.push_back(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args[0])));
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AF_INET,1,0));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,denied));
    code.push_back(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args[1])));
    code.push_back(BPF_STMT(BPF_ALU|BPF_AND|BPF_K,0x0f));
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SOCK_STREAM,1,0));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,denied));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    // Ordinary fork/clone descendants remain inside the same kernel domains.
    constexpr unsigned namespace_flags=CLONE_NEWCGROUP|CLONE_NEWIPC|CLONE_NEWNET|CLONE_NEWNS|
        CLONE_NEWPID|CLONE_NEWUSER|CLONE_NEWUTS|CLONE_PARENT;
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_clone,0,4));
    code.push_back(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(seccomp_data,args[0])));
    code.push_back(BPF_JUMP(BPF_JMP|BPF_JSET|BPF_K,namespace_flags,0,1));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,denied));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    code.push_back(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    sock_fprog program{static_cast<unsigned short>(code.size()),code.data()};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program)==0;
#endif
}

bool limits(bool writable_cookie) noexcept {
    // Per-process ceilings. The existing session owner supplies the wall
    // deadline and process-group cleanup; whole-tree cgroup budgets are separate.
    for(const auto& item:std::array<std::pair<int,rlim_t>,6>{{
        {RLIMIT_CORE,0},{RLIMIT_FSIZE,writable_cookie?static_cast<rlim_t>(cookie_scratch_limit):0},{RLIMIT_NOFILE,64},
        {RLIMIT_AS,768ULL*1024*1024},{RLIMIT_CPU,20},{RLIMIT_NPROC,256}}}){
        rlimit old{};if(getrlimit(item.first,&old)!=0)return false;
        const auto cap=std::min(item.second,old.rlim_cur);rlimit value{cap,cap};
        if(setrlimit(item.first,&value)!=0)return false;
    }
    return true;
}
}

std::optional<std::vector<Rule>> runtime_rules(const Plan& plan){
    std::vector<Rule> rules;rules.reserve(plan.reads.size()+plan.execs.size()+4);
    if(!add_rule(rules,plan.program,plan.interpreter.empty()))return {};
    if(!plan.interpreter.empty()&&!add_rule(rules,plan.interpreter,true))return {};
    for(const auto& path:plan.reads)if(!add_rule(rules,path,false))return {};
    for(const auto& path:plan.execs)if(!add_rule(rules,path,true))return {};
    return rules;
}

bool isolate_namespaces() noexcept {
    const auto uid=getuid(),gid=getgid();
    if(uid==0||geteuid()!=uid||getegid()!=gid||prctl(PR_SET_DUMPABLE,1L,0L,0L,0L)!=0||
        unshare(CLONE_NEWUSER|CLONE_NEWNET|CLONE_NEWPID|CLONE_NEWNS|CLONE_NEWIPC|CLONE_NEWUTS)!=0)return false;
    std::array<char,64> mapping{};
    // Keep the service's non-root numeric ID inside the new user namespace.
    // Kernel capabilities in that namespace are used only during bootstrap.
    auto n=std::snprintf(mapping.data(),mapping.size(),"%u %u 1\n",static_cast<unsigned>(uid),static_cast<unsigned>(uid));
    if(n<=0||static_cast<std::size_t>(n)>=mapping.size()||!write_mapping("/proc/self/uid_map",{mapping.data(),static_cast<std::size_t>(n)})||
        !write_mapping("/proc/self/setgroups","deny\n"))return false;
    n=std::snprintf(mapping.data(),mapping.size(),"%u %u 1\n",static_cast<unsigned>(gid),static_cast<unsigned>(gid));
    return n>0&&static_cast<std::size_t>(n)<mapping.size()&&
        write_mapping("/proc/self/gid_map",{mapping.data(),static_cast<std::size_t>(n)})&&
        prctl(PR_SET_DUMPABLE,0L,0L,0L,0L)==0&&mount(nullptr,"/",nullptr,MS_REC|MS_PRIVATE,nullptr)==0;
}

bool mount_private_proc() noexcept {
    // Must run in the new PID namespace's first child before privilege drop.
    // The parent mount namespace was made private, so this cannot replace the
    // host's proc mount. No host PID view is available to the extractor.
    return getpid()==1&&mount("proc","/proc","proc",MS_NOSUID|MS_NODEV|MS_NOEXEC,nullptr)==0;
}

std::optional<Rule> private_cookie_copy(Fd input){
    if(getpid()!=1||!input)return {};
    struct stat before{},after{};
    if(fstat(input.get(),&before)!=0||!S_ISREG(before.st_mode)||before.st_uid!=geteuid()||before.st_nlink!=1||
        ((before.st_mode&07777)!=0400&&(before.st_mode&07777)!=0600)||before.st_size<=0||
        static_cast<std::uintmax_t>(before.st_size)>max_cookie_bytes)return {};
    struct Secret {
        std::vector<char> bytes;
        ~Secret(){if(!bytes.empty())OPENSSL_cleanse(bytes.data(),bytes.size());}
    } cookie{std::vector<char>(static_cast<std::size_t>(before.st_size))};
    std::size_t offset=0;
    while(offset<cookie.bytes.size()){
        const auto n=read(input.get(),cookie.bytes.data()+offset,cookie.bytes.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return {};
        offset+=static_cast<std::size_t>(n);
    }
    if(fstat(input.get(),&after)!=0||!native_pinned_detail::same(before,after))return {};
    input.reset();
    return private_cookie_jar({cookie.bytes.data(),cookie.bytes.size()});
}

std::optional<Rule> private_cookie_jar(std::string_view content){
#ifdef LANDLOCK_ACCESS_FS_TRUNCATE
    if(getpid()!=1||!youtube_cookie_jar(content))return {};
    // This mount exists only in the private child mount namespace. No host
    // cookie is writable or present in the extractor's admitted rule set.
    struct stat mountpoint{};
    if(lstat("/tmp",&mountpoint)!=0||!S_ISDIR(mountpoint.st_mode))return {};
    const auto options="size=1m,nr_inodes=8,mode=0700,uid="+std::to_string(getuid())+",gid="+std::to_string(getgid());
    if(mount("tmpfs","/tmp","tmpfs",MS_NOSUID|MS_NODEV|MS_NOEXEC,options.c_str())!=0)return {};
    Fd copy(open(cookie_scratch.data(),O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600));
    if(!copy)return {};
    std::size_t offset=0;
    while(offset<content.size()){
        const auto n=write(copy.get(),content.data()+offset,content.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return {};
        offset+=static_cast<std::size_t>(n);
    }
    Fd rule(open(cookie_scratch.data(),O_PATH|O_CLOEXEC|O_NOFOLLOW));
    if(!rule)return {};
    return Rule{std::move(rule),read_file|LANDLOCK_ACCESS_FS_WRITE_FILE|LANDLOCK_ACCESS_FS_TRUNCATE};
#else
    (void)content;return {};
#endif
}

bool restrict_extractor(std::span<const Rule> rules,bool writable_cookie){
    return drop_privileges()&&landlock(rules)&&limits(writable_cookie)&&seccomp_filter();
}

bool close_extra_descriptors() noexcept {
#ifdef SYS_close_range
    return syscall(SYS_close_range,3U,UINT_MAX,0U)==0;
#else
    return false;
#endif
}

Fd loopback_listener(std::uint16_t& port) noexcept {
    Fd listener(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0));if(!listener)return Fd{};
    ifreq iface{};std::memcpy(iface.ifr_name,"lo",3);
    if(ioctl(listener.get(),SIOCGIFFLAGS,&iface)!=0)return Fd{};
    iface.ifr_flags=static_cast<short>(iface.ifr_flags|IFF_UP);
    if(ioctl(listener.get(),SIOCSIFFLAGS,&iface)!=0)return Fd{};
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(bind(listener.get(),reinterpret_cast<const sockaddr*>(&address),sizeof address)!=0||listen(listener.get(),8)!=0)return Fd{};
    socklen_t size=sizeof address;
    if(getsockname(listener.get(),reinterpret_cast<sockaddr*>(&address),&size)!=0||size!=sizeof address||!address.sin_port)return Fd{};
    port=ntohs(address.sin_port);return listener;
}

bool send_listener(int channel,int listener) noexcept {
    char marker='L';iovec data{&marker,1};
    alignas(cmsghdr) std::array<char,CMSG_SPACE(sizeof(int))> control{};
    msghdr message{};message.msg_iov=&data;message.msg_iovlen=1;message.msg_control=control.data();message.msg_controllen=control.size();
    auto* cmsg=CMSG_FIRSTHDR(&message);cmsg->cmsg_level=SOL_SOCKET;cmsg->cmsg_type=SCM_RIGHTS;cmsg->cmsg_len=CMSG_LEN(sizeof listener);
    std::memcpy(CMSG_DATA(cmsg),&listener,sizeof listener);
    return sendmsg(channel,&message,MSG_NOSIGNAL)==1;
}

Fd receive_listener(int channel,Clock::time_point deadline) noexcept {
    while(Clock::now()<deadline){
        pollfd wait{channel,POLLIN,0};const auto ready=poll(&wait,1,20);
        if(ready<0&&errno==EINTR)continue;
        if(ready<0)return Fd{};
        if(ready==0)continue;
        char marker=0;iovec data{&marker,1};
        alignas(cmsghdr) std::array<char,CMSG_SPACE(sizeof(int))> control{};
        msghdr message{};message.msg_iov=&data;message.msg_iovlen=1;message.msg_control=control.data();message.msg_controllen=control.size();
        const auto n=recvmsg(channel,&message,MSG_CMSG_CLOEXEC);
        int raw=-1;unsigned received=0;
        for(auto* cmsg=CMSG_FIRSTHDR(&message);cmsg;cmsg=CMSG_NXTHDR(&message,cmsg)){
            if(cmsg->cmsg_level!=SOL_SOCKET||cmsg->cmsg_type!=SCM_RIGHTS||cmsg->cmsg_len<CMSG_LEN(0))continue;
            const auto count=(cmsg->cmsg_len-CMSG_LEN(0))/sizeof(int);
            for(std::size_t i=0;i<count;++i){
                int incoming=-1;std::memcpy(&incoming,CMSG_DATA(cmsg)+i*sizeof(int),sizeof incoming);
                if(received++==0)raw=incoming;else if(incoming>=0)(void)close(incoming);
            }
        }
        Fd listener(raw);
        if(n!=1||marker!='L'||received!=1||(message.msg_flags&(MSG_CTRUNC|MSG_TRUNC))||!listener)return Fd{};
        int state=0;socklen_t size=sizeof state;
        sockaddr_in bound{};socklen_t bound_size=sizeof bound;
        if(getsockopt(raw,SOL_SOCKET,SO_ACCEPTCONN,&state,&size)!=0||state!=1||
            getsockname(raw,reinterpret_cast<sockaddr*>(&bound),&bound_size)!=0||bound_size!=sizeof bound||
            bound.sin_family!=AF_INET||bound.sin_addr.s_addr!=htonl(INADDR_LOOPBACK))return Fd{};
        return listener;
    }
    return Fd{};
}
}
