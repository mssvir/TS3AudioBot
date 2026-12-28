// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native web service configuration and static-file adapter.
// Public HTTP/TLS listener and reverse-proxy integration are separate.
#pragma once
#include "mssv/native_config_repository.h"
#include "mssv/native_http_local_pool.h"
#include <filesystem>
namespace mssv {
struct NativeWebPlan {
    enum class Bind {disabled,any,loopback,explicit_hosts};
    Bind bind=Bind::disabled;bool api=false,interface=false,api_implicit=false;
    std::uint16_t port=0;std::vector<std::string> hosts;
    static constexpr std::size_t max_request_body=3000000;
};
inline std::optional<NativeWebPlan> native_web_plan(bool api,bool ui,std::span<const std::string> hosts,unsigned port){
    NativeWebPlan plan;plan.api=api||ui;plan.interface=ui;plan.api_implicit=ui&&!api;
    if(!plan.api)return plan;
    if(!port||port>65535||hosts.empty()||hosts.size()>64)return {};
    plan.port=static_cast<std::uint16_t>(port);
    for(auto& h:hosts){
        if(h.empty()||h.size()>256||h.find('\0')!=h.npos||h.find_first_of("\r\n\t ")!=h.npos)return {};
        if(h=="*"){plan.bind=NativeWebPlan::Bind::any;plan.hosts={"*"};return plan;}
    }
    plan.bind=hosts.size()==1&&hosts.front()=="localhost"?NativeWebPlan::Bind::loopback:NativeWebPlan::Bind::explicit_hosts;
    plan.hosts.assign(hosts.begin(),hosts.end());return plan;
}
inline std::optional<std::filesystem::path> native_find_web_folder(const std::filesystem::path& configured,
    std::filesystem::path working,const std::filesystem::path& executable_dir){
    auto find=[](const std::filesystem::path& p)->std::optional<std::filesystem::path>{
        std::error_code ec;if(!std::filesystem::is_directory(p,ec)||ec)return {};
        auto result=std::filesystem::canonical(p,ec);if(ec)return {};return result;
    };
    if(!configured.empty())return find(configured);
    for(int i=0;i<5;++i){
        if(auto p=find(working/"WebInterface"))return p;
        working=working.parent_path();
    }
    return find(executable_dir/"WebInterface");
}
struct NativeStaticFile {std::string content_type,body;};
class NativeStaticWebRoot {
    using Fd=native_config_io_detail::Fd;
    Fd root_;
    static bool safe_path_part(std::string_view p)noexcept{
        if(p.empty()||p.size()>255||p=="."||p==".."||p.front()=='.')return false;
        for(unsigned char c:p)if(c<33||c==127||c=='\\'||c=='%'||c==':'||c=='?'||c=='#')return false;
        return true;
    }
    static bool public_dir(int fd)noexcept{
        struct stat st{};return fd>=0&&fstat(fd,&st)==0&&S_ISDIR(st.st_mode)&&!(st.st_mode&0022)&&(st.st_uid==0||st.st_uid==geteuid());
    }
    static std::string_view mime(std::string_view path)noexcept{
        if(path.ends_with(".html"))return "text/html; charset=utf-8";
        if(path.ends_with(".css"))return "text/css; charset=utf-8";
        if(path.ends_with(".js"))return "text/javascript; charset=utf-8";
        if(path.ends_with(".json"))return "application/json";
        if(path.ends_with(".png"))return "image/png";
        if(path.ends_with(".jpg")||path.ends_with(".jpeg"))return "image/jpeg";
        if(path.ends_with(".svg"))return "image/svg+xml";
        if(path.ends_with(".ico"))return "image/x-icon";
        if(path.ends_with(".woff2"))return "font/woff2";
        if(path.ends_with(".woff"))return "font/woff";
        return {};
    }
public:
    // The launcher provides a dedicated static-only directory. This is
    // deliberately not an arbitrary document root chosen by HTTP callers.
    explicit NativeStaticWebRoot(int root):root_(openat(root,".",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC)){}
    std::optional<NativeStaticFile> read(std::string_view path)const{
        if(!public_dir(root_.value)||!path.starts_with("/")||path.size()>2048||path.starts_with("/api/")||path=="/api")return {};
        path.remove_prefix(1);if(path.empty())path="index.html";
        auto type=mime(path);if(type.empty())return {};
        Fd dir(openat(root_.value,".",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));if(!dir)return {};
        while(true){
            auto slash=path.find('/');auto part=path.substr(0,slash);if(!safe_path_part(part))return {};
            std::string name(part);
            if(slash!=path.npos){
                Fd child(openat(dir.value,name.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
                if(!public_dir(child.value))return {};
                std::swap(dir.value,child.value);path.remove_prefix(slash+1);continue;
            }
            Fd file(openat(dir.value,name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK));
            struct stat a{},b{};
            if(!file||fstat(file.value,&a)!=0||!S_ISREG(a.st_mode)||a.st_nlink!=1||(a.st_mode&0022)||
                (a.st_uid!=0&&a.st_uid!=geteuid())||a.st_size<0||a.st_size>8*1024*1024)return {};
            std::string body(static_cast<std::size_t>(a.st_size),'\0');std::size_t off=0;
            while(off<body.size()){
                auto n=pread(file.value,body.data()+off,body.size()-off,static_cast<off_t>(off));
                if(n<0&&errno==EINTR)continue;
                if(n<=0)return {};
                off+=static_cast<std::size_t>(n);
            }
            if(fstat(file.value,&b)!=0||!native_config_io_detail::same(a,b))return {};
            return NativeStaticFile{std::string(type),std::move(body)};
        }
    }
};
}
