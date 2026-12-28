// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native port of Audio/NativeSessionLibrary.cs, optional validation loader.
// The linked native service does not need a dynamic managed bridge.
#pragma once
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <array>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
namespace mssv {
namespace native_pinned_detail {
inline constexpr std::size_t max_image=64*1024*1024;
inline int hex(char c)noexcept{
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    if(c>='A'&&c<='F')return c-'A'+10;
    return -1;
}
inline bool path_ok(std::string_view s)noexcept{
    if(s.size()<2||s.size()>4096||s.front()!='/'||s.find('\0')!=s.npos||s.back()=='/')return false;
    s.remove_prefix(1);
    while(!s.empty()){
        auto end=s.find('/');auto part=s.substr(0,end);
        if(part.empty()||part=="."||part=="..")return false;
        if(end==s.npos)break;
        s.remove_prefix(end+1);
    }return true;
}
inline bool immutable_system_parents(std::string_view path){
    if(!path_ok(path))return false;
    struct Directory {
        int fd=-1;
        ~Directory(){if(fd>=0)(void)close(fd);}
    } parent{open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC)};
    const auto trusted=[](int fd){
        struct stat st{};
        return fd>=0&&fstat(fd,&st)==0&&S_ISDIR(st.st_mode)&&st.st_uid==0&&!(st.st_mode&(S_IWGRP|S_IWOTH));
    };
    if(!trusted(parent.fd))return false;
    path.remove_prefix(1);
    for(auto slash=path.find('/');slash!=path.npos;slash=path.find('/')){
        const std::string component(path.substr(0,slash));
        Directory next{openat(parent.fd,component.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW)};
        if(!trusted(next.fd))return false;
        std::swap(parent.fd,next.fd);path.remove_prefix(slash+1);
    }
    return true;
}
inline bool admitted(const struct stat& st,bool service)noexcept{
    return S_ISREG(st.st_mode)&&!(st.st_mode&0022)&&st.st_size>0&&
        static_cast<std::uintmax_t>(st.st_size)<=max_image&&
        (st.st_uid==0||(!service&&st.st_uid==geteuid()));
}
inline bool same(const struct stat& a,const struct stat& b)noexcept{
    return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&a.st_mode==b.st_mode&&a.st_uid==b.st_uid&&
        a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec&&
        a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec;
}
}
class NativeVerifiedSessionImage {
    int fd_=-1;
    struct stat identity_{};
    explicit NativeVerifiedSessionImage(int fd):fd_(fd){}
public:
    NativeVerifiedSessionImage(const NativeVerifiedSessionImage&)=delete;
    NativeVerifiedSessionImage& operator=(const NativeVerifiedSessionImage&)=delete;
    NativeVerifiedSessionImage(NativeVerifiedSessionImage&& o)noexcept:fd_(std::exchange(o.fd_,-1)),identity_(o.identity_){}
    ~NativeVerifiedSessionImage(){if(fd_>=0)(void)close(fd_);}
    [[nodiscard]] int fd()const noexcept{return fd_;}
    [[nodiscard]] bool unchanged()const noexcept{
        struct stat st{};return fd_>=0&&fstat(fd_,&st)==0&&native_pinned_detail::same(identity_,st);
    }
    [[nodiscard]] static std::optional<NativeVerifiedSessionImage> open(std::string_view path,std::string_view digest,bool service){
        using namespace native_pinned_detail;
#if !defined(__linux__) || !(defined(__x86_64__) || defined(__aarch64__))
        return {};
#else
        if(!path_ok(path)||digest.size()!=64||(service&&geteuid()==0))return {};
        std::array<unsigned char,32> expected{};
        for(std::size_t i=0;i<expected.size();++i){
            auto a=hex(digest[2*i]),b=hex(digest[2*i+1]);if(a<0||b<0)return {};
            expected[i]=static_cast<unsigned char>((a<<4)|b);
        }
        auto filename=std::string(path);
        auto fd=::open(filename.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK|O_NOCTTY);
        if(fd<0)return {};
        NativeVerifiedSessionImage image(fd);
        struct stat before{},after{};
        if(fstat(fd,&before)!=0||!admitted(before,service))return {};
        std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(),EVP_MD_CTX_free);
        if(!hash||EVP_DigestInit_ex(hash.get(),EVP_sha256(),nullptr)!=1)return {};
        std::array<unsigned char,65536> buffer{};std::size_t offset=0;
        const auto size=static_cast<std::size_t>(before.st_size);
        while(offset<size){
            auto n=pread(fd,buffer.data(),std::min(buffer.size(),size-offset),static_cast<off_t>(offset));
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return {};
            if(EVP_DigestUpdate(hash.get(),buffer.data(),static_cast<std::size_t>(n))!=1)return {};
            offset+=static_cast<std::size_t>(n);
        }
        std::array<unsigned char,32> actual{};unsigned len=0;
        if(EVP_DigestFinal_ex(hash.get(),actual.data(),&len)!=1||len!=actual.size()||
            CRYPTO_memcmp(actual.data(),expected.data(),actual.size())!=0||
            fstat(fd,&after)!=0||!admitted(after,service)||!same(before,after))return {};
        image.identity_=after;return std::optional<NativeVerifiedSessionImage>(std::move(image));
#endif
    }
};
// Trusted launcher must independently pin the image/dependencies and keep
// the inode immutable. Digest validation is not a sandbox for ELF code.
// Owner must outlive all borrowed symbols and session objects.
class NativePinnedSessionLibrary {
    NativeVerifiedSessionImage image_;
    void* handle_=nullptr;
    explicit NativePinnedSessionLibrary(NativeVerifiedSessionImage image):image_(std::move(image)){}
public:
    static constexpr std::string_view import_name="mssv_pinned_process_session_v1";
    NativePinnedSessionLibrary(const NativePinnedSessionLibrary&)=delete;
    NativePinnedSessionLibrary& operator=(const NativePinnedSessionLibrary&)=delete;
    ~NativePinnedSessionLibrary(){if(handle_)dlclose(handle_);}
    [[nodiscard]] void* symbol(const char* name)const noexcept{return handle_&&name?dlsym(handle_,name):nullptr;}
    [[nodiscard]] static std::unique_ptr<NativePinnedSessionLibrary> load(std::string_view path,std::string_view digest,bool service){
        auto image=NativeVerifiedSessionImage::open(path,digest,service);if(!image)return {};
        auto library=std::unique_ptr<NativePinnedSessionLibrary>(new NativePinnedSessionLibrary(std::move(*image)));
        if(!library->image_.unchanged())return {};
        auto fdpath="/proc/self/fd/"+std::to_string(library->image_.fd());
        library->handle_=dlopen(fdpath.c_str(),RTLD_NOW|RTLD_LOCAL);
        if(!library->handle_||!library->image_.unchanged())return {};
        for(auto name:{"mssv_session_abi_version","mssv_session_configure_limit","mssv_session_open",
            "mssv_session_take_stdin","mssv_session_take_stdout","mssv_session_poll_exit","mssv_session_duration_ms",
            "mssv_session_stop","mssv_session_destroy"})if(!library->symbol(name))return {};
        return library;
    }
    // Explicit independent service and validation selections.
    [[nodiscard]] static std::unique_ptr<NativePinnedSessionLibrary> from_environment(bool service){
        const auto* path=std::getenv(service?"MSSV_NATIVE_SESSION_LIBRARY":"MSSV_TEST_NATIVE_LIBRARY");
        const auto* digest=std::getenv(service?"MSSV_NATIVE_SESSION_SHA256":"MSSV_TEST_NATIVE_SHA256");
        return path&&digest?load(path,digest,service):nullptr;
    }
};
} // namespace mssv
