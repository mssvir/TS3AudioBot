// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <algorithm>
#include <sys/utsname.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <cerrno>
namespace mssv {
// Build identity comes from the build system, not a guessed release.
struct NativeBuildData {
    std::string version="<?>",branch="<?>",commit_sha="<?>",configuration="<?>";
    std::string short_text()const{return version+"/"+branch+"/"+commit_sha.substr(0,8);}
    std::string long_text()const{return "\nVersion: "+version+"\nBranch: "+branch+"\nCommitHash: "+commit_sha;}
};
struct NativePlatformVersion {
    std::string runtime="C++20",full_name;
    std::array<unsigned,4> version{};
    std::string semver()const{
        auto s=std::to_string(version[0])+"."+std::to_string(version[1])+"."+std::to_string(version[2]);
        if(version[3])s+="."+std::to_string(version[3]);
        return s;
    }
};
inline NativePlatformVersion native_runtime_data(){
    NativePlatformVersion out;
#if defined(__clang__)
    out.version={__clang_major__,__clang_minor__,__clang_patchlevel__,0};
    out.full_name="Native C++20 (Clang "+out.semver()+")";
#elif defined(__GNUC__)
    out.version={__GNUC__,__GNUC_MINOR__,__GNUC_PATCHLEVEL__,0};
    out.full_name="Native C++20 (GCC "+out.semver()+")";
#else
    out.full_name="Native C++20";
#endif
    return out;
}
// Bounded reads of OS-owned text, without shell commands or child process.
inline std::optional<std::string> native_system_read(const char* path,std::size_t limit){
    if(!path||!limit||limit>65536)return {};
    int fd=::open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if(fd<0)return {};
    struct Guard{int fd;~Guard(){(void)::close(fd);}} guard{fd};
    std::string out;std::array<char,4096> buf{};
    for(;;){
        auto n=::read(fd,buf.data(),std::min(buf.size(),limit-out.size()+1));
        if(n<0&&errno==EINTR)continue;
        if(n<0||static_cast<std::size_t>(n)>limit-out.size())return {};
        if(!n)return out;
        out.append(buf.data(),static_cast<std::size_t>(n));
    }
}
inline std::string native_os_release_field(std::string_view text,std::string_view key){
    while(!text.empty()){
        auto end=text.find('\n');auto row=text.substr(0,end);
        if(row.ends_with('\r'))row.remove_suffix(1);
        auto eq=row.find('=');
        if(eq!=row.npos&&row.substr(0,eq)==key){
            auto s=row.substr(eq+1);
            if(s.size()>1&&((s.front()=='"'&&s.back()=='"')||(s.front()=='\''&&s.back()=='\''))){
                auto quote=s.front();s.remove_prefix(1);s.remove_suffix(1);
                if(quote=='"'){
                    std::string value;
                    for(std::size_t i=0;i<s.size();++i){
                        if(s[i]=='\\'&&i+1<s.size()&&(s[i+1]=='\\'||s[i+1]=='"'||s[i+1]=='$'||s[i+1]==0x60))++i;
                        value+=s[i];
                    }
                    return value;
                }
            }
            return std::string(s);
        }
        if(end==text.npos)break;
        text.remove_prefix(end+1);
    }
    return {};
}
inline std::string native_platform_data(){
    utsname u{};bool known=::uname(&u)==0;
    std::string name=known?u.sysname:"Linux",version=known?u.release:"<?>";
    auto data=native_system_read("/etc/os-release",65536);
    if(!data)data=native_system_read("/usr/lib/os-release",65536);
    if(data){
        for(auto key:{"NAME","ID","PRETTY_NAME"}){auto v=native_os_release_field(*data,key);if(!v.empty()){name=std::move(v);break;}}
        for(auto key:{"VERSION","VERSION_ID"}){auto v=native_os_release_field(*data,key);if(!v.empty()){version=std::move(v);break;}}
    }
    return name+" "+version+(sizeof(void*)==8?" (64bit)":" (32bit)");
}
struct NativeSystemSample {std::uint64_t memory_bytes=0;double cpu=0.;};
// No worker thread: the existing owner samples once per second.
// CPU is process CPU time / elapsed monotonic time, not divided by core count.
// First reading only establishes baseline; invalid samples do not enter history.
class NativeSystemMonitor {
    std::array<NativeSystemSample,60> history_{};
    std::size_t head_=0,count_=0;
    std::optional<std::uint64_t> last_wall_,last_cpu_;
    static std::optional<std::uint64_t> cpu_ns()noexcept{
        timespec t{};
        if(::clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t)!=0||t.tv_sec<0||t.tv_nsec<0||t.tv_nsec>=1000000000L)return {};
        auto seconds=static_cast<std::uint64_t>(t.tv_sec);
        if(seconds>(std::numeric_limits<std::uint64_t>::max()-static_cast<std::uint64_t>(t.tv_nsec))/1000000000ULL)return {};
        return seconds*1000000000ULL+static_cast<std::uint64_t>(t.tv_nsec);
    }
    static std::optional<std::uint64_t> resident_bytes(){
        auto data=native_system_read("/proc/self/statm",4096);if(!data)return {};
        std::string_view s=*data;
        auto at=s.find_first_of(" \t");if(at==s.npos)return {};
        s.remove_prefix(at);at=s.find_first_not_of(" \t");if(at==s.npos)return {};s.remove_prefix(at);
        auto n=s.find_first_of(" \t\r\n");s=s.substr(0,n);
        std::uint64_t pages=0;auto r=std::from_chars(s.data(),s.data()+s.size(),pages);
        auto page=::sysconf(_SC_PAGESIZE);
        if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||page<=0||
            pages>std::numeric_limits<std::uint64_t>::max()/static_cast<std::uint64_t>(page))return {};
        return pages*static_cast<std::uint64_t>(page);
    }
public:
    bool observe(std::uint64_t wall_ns,std::uint64_t process_ns,std::uint64_t rss)noexcept{
        if(!last_wall_){last_wall_=wall_ns;last_cpu_=process_ns;return true;}
        if(wall_ns<=*last_wall_||process_ns<*last_cpu_)return false;
        auto ratio=static_cast<double>(process_ns-*last_cpu_)/static_cast<double>(wall_ns-*last_wall_);
        last_wall_=wall_ns;last_cpu_=process_ns;
        history_[(head_+count_)%history_.size()]={rss,ratio};
        if(count_<history_.size())++count_;else head_=(head_+1)%history_.size();
        return true;
    }
    bool sample(std::uint64_t monotonic_ns){
        auto cpu=cpu_ns();auto rss=resident_bytes();return cpu&&rss&&observe(monotonic_ns,*cpu,*rss);
    }
    std::size_t count()const noexcept{return count_;}
    std::optional<NativeSystemSample> at(std::size_t i)const noexcept{
        if(i>=count_)return {};
        return history_[(head_+i)%history_.size()];
    }
};
}
