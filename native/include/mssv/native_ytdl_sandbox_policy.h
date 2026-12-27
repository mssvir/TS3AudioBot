// Licensed under OSL-3.0. Strict owner-defined sandbox launch protocol.
#pragma once
#include "mssv/native_https_pin.h"
#include "mssv/native_ytdl_backend.h"
#include <array>
#include <charconv>
#include <map>

namespace mssv {
inline constexpr int ytdl_sandbox_unavailable=120,ytdl_sandbox_denied=121,
    ytdl_sandbox_timeout=122,ytdl_sandbox_failed=123,ytdl_sandbox_credentials=124,
    ytdl_provider_timeout=125,ytdl_provider_not_found=126,ytdl_provider_authentication=127,
    ytdl_provider_no_format=128,ytdl_provider_network=129;

struct NativeYtdlEgressPin {std::string host,ipv4;};
struct NativeYtdlSandboxProfile {
    std::vector<NativeYtdlEgressPin> pins;
    std::vector<std::string> read_paths;
    std::vector<std::string> executable_dependencies;
    std::string node_runtime; // explicit pinned Node binary, empty by default
    std::string cookie_file; // explicit owner-private Netscape jar, empty by default
    std::uint16_t upstream_proxy_port=0; // optional administrator-owned HTTP CONNECT on 127.0.0.1
};

namespace ytdl_sandbox_detail {
inline constexpr std::size_t max_pins=64,max_reads=128,max_execs=16;
using Pins=std::map<std::string,std::string,std::less<>>;

// Match only complete provider error lines. Categories preserve the reference
// precedence, and no diagnostic text leaves the trusted helper.
inline int classify_provider_error(std::string_view line) noexcept {
    const auto equals=[](unsigned char a,unsigned char b){
        return (a>='A'&&a<='Z'?a+('a'-'A'):a)==b;
    };
    constexpr std::string_view prefix="error:";
    if(line.size()<prefix.size()||!std::ranges::equal(line.substr(0,prefix.size()),prefix,equals))return 0;
    const auto contains=[&](std::string_view phrase){return std::search(line.begin(),line.end(),phrase.begin(),phrase.end(),equals)!=line.end();};
    if(contains("timeout")||contains("timed out"))return ytdl_provider_timeout;
    if(contains("video unavailable")||contains("video not available")||contains("video is unavailable")||
        contains("video has been removed")||contains("video is not available")||contains("private video")||
        contains("video is private"))return ytdl_provider_not_found;
    if(contains("sign in")||contains("login required")||contains("members-only")||contains("requires payment")||
        contains("confirm your age")||contains("age-restricted"))return ytdl_provider_authentication;
    if(contains("no formats found")||contains("no video formats")||contains("requested format not available"))return ytdl_provider_no_format;
    if(contains("unable to download")||contains("http error")||contains("connection")||contains("network"))return ytdl_provider_network;
    return 0;
}

inline bool youtube_egress_host(std::string_view host) noexcept {
    return native_https_dns_host(host)&&(host=="youtube.com"||host.ends_with(".youtube.com")||
        host.ends_with(".googlevideo.com")||host.ends_with(".ytimg.com")||host=="youtubei.googleapis.com"||
        host=="www.googleapis.com");
}
inline std::optional<Pins> admitted_pins(std::span<const NativeYtdlEgressPin> values){
    if(values.empty()||values.size()>max_pins)return {};
    Pins pins;
    for(const auto& pin:values){
        if(!youtube_egress_host(pin.host)||!native_public_ipv4(pin.ipv4)||!pins.emplace(pin.host,pin.ipv4).second)
            return {};
    }
    return pins;
}
inline bool normalized_path(std::string_view path) noexcept {
    if(path.size()<2||path.size()>4096||path.front()!='/'||path.back()=='/'||path.find('\0')!=path.npos)return false;
    path.remove_prefix(1);
    while(!path.empty()){
        const auto next=path.find('/');const auto component=path.substr(0,next);
        if(component.empty()||component=="."||component==".."||
            !std::ranges::all_of(component,[](unsigned char c){return c>0x20&&c<0x7f&&c!='\\';}))return false;
        if(next==path.npos)break;
        path.remove_prefix(next+1);
    }
    return true;
}
inline bool runtime_read_path(std::string_view path) noexcept {
    return normalized_path(path)&&(path=="/usr/lib"||path.starts_with("/usr/lib/")||
        path=="/usr/lib64"||path.starts_with("/usr/lib64/")||path.starts_with("/usr/share/")||
        path.starts_with("/usr/bin/")||path.starts_with("/usr/local/lib/")||path.starts_with("/usr/local/bin/")||
        path.starts_with("/opt/mssv-ytdl/")||path=="/opt/mssv-ytdl"||path=="/etc/ld.so.cache"||
        path=="/etc/ssl/certs"||path.starts_with("/etc/ssl/certs/")||path=="/etc/localtime"||
        path=="/dev/null"||path=="/dev/urandom");
}
inline bool runtime_exec_path(std::string_view path) noexcept {
    return runtime_read_path(path)&&(path.starts_with("/usr/lib/")||path.starts_with("/usr/lib64/")||
        path.starts_with("/usr/bin/")||path.starts_with("/usr/local/bin/")||path.starts_with("/opt/mssv-ytdl/"));
}
inline bool node_runtime_path(std::string_view path) noexcept {
    return runtime_exec_path(path)&&path.ends_with("/node")&&path.find(':')==path.npos;
}
inline bool readable_device(std::string_view path) noexcept {
    return path=="/dev/null"||path=="/dev/urandom";
}
inline constexpr std::string_view cookie_directory="/var/lib/mssv-ytdl/";
inline constexpr std::string_view cookie_scratch="/tmp/mssv-ytdl-cookie.txt";
inline constexpr std::size_t max_cookie_bytes=256*1024,cookie_scratch_limit=512*1024;
inline bool cookie_source_path(std::string_view path) noexcept {
    if(!normalized_path(path)||!path.starts_with(cookie_directory))return false;
    path.remove_prefix(cookie_directory.size());
    return path.size()>4&&path.size()<=128&&path.ends_with(".txt")&&
        std::ranges::all_of(path,[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||
            (c>='0'&&c<='9')||c=='-'||c=='_'||c=='.';});
}
inline bool youtube_cookie_jar(std::string_view content) noexcept {
    if(content.empty()||content.size()>max_cookie_bytes)return false;
    std::size_t rows=0;bool header=false;
    while(!content.empty()){
        const auto newline=content.find('\n');auto line=content.substr(0,newline);
        content=newline==content.npos?std::string_view{}:content.substr(newline+1);
        if(line.ends_with('\r'))line.remove_suffix(1);
        if(line.size()>16384||!std::ranges::all_of(line,[](unsigned char c){return c=='\t'||(c>=32&&c<127);}))return false;
        if(!header){
            if(line!="# Netscape HTTP Cookie File"&&line!="# HTTP Cookie File")return false;
            header=true;continue;
        }
        if(line.empty()||(line.starts_with('#')&&!line.starts_with("#HttpOnly_")))continue;
        if(++rows>1024)return false;
        if(line.starts_with("#HttpOnly_"))line.remove_prefix(10);
        std::array<std::string_view,7> fields{};
        for(std::size_t i=0;i<fields.size();++i){
            const auto tab=line.find('\t');
            if((i+1==fields.size())!=(tab==line.npos))return false;
            fields[i]=line.substr(0,tab);
            if(tab!=line.npos)line.remove_prefix(tab+1);
        }
        auto host=fields[0];const bool subdomains=host.starts_with('.');if(subdomains)host.remove_prefix(1);
        if(!native_https_dns_host(host)||(host!="youtube.com"&&!host.ends_with(".youtube.com"))||
            fields[1]!=(subdomains?"TRUE":"FALSE")||!fields[2].starts_with('/')||
            (fields[3]!="TRUE"&&fields[3]!="FALSE")||fields[5].empty())return false;
        std::uint64_t expiry=0;const auto value=fields[4];
        const auto parsed=std::from_chars(value.data(),value.data()+value.size(),expiry);
        if(value.empty()||parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size())return false;
    }
    return header&&rows>0;
}

struct Plan {
    Pins pins;
    std::string program,interpreter,node_runtime,cookie_file;
    std::vector<std::string> reads,execs,arguments;
    std::uint16_t upstream_proxy_port=0;
};

// Used on both sides of the launch boundary. No user request can choose a
// proxy, local file, downloader, executable or arbitrary option.
inline std::optional<Plan> parse_plan(std::span<const std::string> args){
    if(args.empty()||args.front()!="--mssv-ytdl-sandbox-v1"||args.size()>256)return {};
    std::size_t bytes=0;
    for(const auto& arg:args){
        if(arg.size()>=65536||arg.find('\0')!=arg.npos||arg.size()+1>65536-bytes)return {};
        bytes+=arg.size()+1;
    }
    Plan out;std::vector<NativeYtdlEgressPin> pins;std::size_t i=1;
    for(;i<args.size()&&args[i]!="--";++i){
        const std::string_view option=args[i];
        if(option.starts_with("--pin=")){
            auto value=option.substr(6);auto delimiter=value.find('=');
            if(delimiter==value.npos||pins.size()==max_pins)return {};
            pins.push_back({std::string(value.substr(0,delimiter)),std::string(value.substr(delimiter+1))});
        }else if(option.starts_with("--read=")){
            auto path=option.substr(7);
            if(!runtime_read_path(path)||out.reads.size()==max_reads||std::ranges::find(out.reads,path)!=out.reads.end())return {};
            out.reads.emplace_back(path);
        }else if(option.starts_with("--execute=")){
            auto path=option.substr(10);
            if(!runtime_exec_path(path)||out.execs.size()==max_execs||std::ranges::find(out.execs,path)!=out.execs.end())return {};
            out.execs.emplace_back(path);
        }else if(option.starts_with("--program=")){
            auto path=option.substr(10);
            if(!out.program.empty()||!runtime_exec_path(path))return {};
            out.program=path;
        }else if(option.starts_with("--python=")){
            auto path=option.substr(9);
            if(!out.interpreter.empty()||!runtime_exec_path(path))return {};
            out.interpreter=path;
        }else if(option.starts_with("--node=")){
            auto path=option.substr(7);
            if(!out.node_runtime.empty()||!node_runtime_path(path))return {};
            out.node_runtime=path;
        }else if(option.starts_with("--cookie=")){
            auto path=option.substr(9);
            if(!out.cookie_file.empty()||!cookie_source_path(path))return {};
            out.cookie_file=path;
        }else if(option.starts_with("--upstream-proxy-port=")){
            auto value=option.substr(std::string_view("--upstream-proxy-port=").size());
            unsigned port=0;const auto parsed=std::from_chars(value.data(),value.data()+value.size(),port);
            if(out.upstream_proxy_port||value.empty()||parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||!port||port>65535)return {};
            out.upstream_proxy_port=static_cast<std::uint16_t>(port);
        }else return {};
    }
    if(i==args.size()||out.program.empty()||out.program==out.interpreter)return {};
    if(!out.node_runtime.empty()&&(out.node_runtime==out.program||out.node_runtime==out.interpreter||
        std::ranges::find(out.execs,out.node_runtime)==out.execs.end()||
        std::ranges::find(out.reads,out.node_runtime)==out.reads.end()))return {};
    auto endpoints=admitted_pins(pins);if(!endpoints)return {};
    out.pins=std::move(*endpoints);out.arguments.assign(args.begin()+static_cast<std::ptrdiff_t>(i+1),args.end());
    if(!ytdl_backend_detail::valid_metadata_invocation({out.program,out.arguments}))return {};
    return out;
}

inline std::vector<std::string> make_plan(const NativeYtdlSandboxProfile& profile,
    const NativeYtdlInvocation& invocation,std::string_view interpreter){
    std::vector<std::string> args{"--mssv-ytdl-sandbox-v1","--program="+invocation.executable};
    if(!interpreter.empty())args.push_back("--python="+std::string(interpreter));
    if(!profile.node_runtime.empty())args.push_back("--node="+profile.node_runtime);
    if(!profile.cookie_file.empty())args.push_back("--cookie="+profile.cookie_file);
    if(profile.upstream_proxy_port)args.push_back("--upstream-proxy-port="+std::to_string(profile.upstream_proxy_port));
    for(const auto& pin:profile.pins)args.push_back("--pin="+pin.host+"="+pin.ipv4);
    for(const auto& path:profile.read_paths)args.push_back("--read="+path);
    for(const auto& path:profile.executable_dependencies)args.push_back("--execute="+path);
    args.emplace_back("--");args.insert(args.end(),invocation.arguments.begin(),invocation.arguments.end());
    return args;
}

// The outer relay sees only an independently admitted numeric target. No
// child-controlled hostname, proxy credentials, or request headers escape.
inline std::optional<std::string> upstream_connect_request(std::string_view ip){
    if(!native_public_ipv4(ip))return {};
    const auto authority=std::string(ip)+":443";
    return "CONNECT "+authority+" HTTP/1.1\r\nHost: "+authority+"\r\n\r\n";
}
inline bool upstream_connect_accepted(std::string_view response)noexcept{
    if(response.size()>8192||!response.ends_with("\r\n\r\n")||response.find('\0')!=response.npos)return false;
    const auto end=response.find("\r\n");const auto status=response.substr(0,end);
    if(!(status=="HTTP/1.1 200"||status=="HTTP/1.0 200"||status.starts_with("HTTP/1.1 200 ")||status.starts_with("HTTP/1.0 200 "))||
        !std::ranges::all_of(status,[](unsigned char ch){return ch>=32&&ch<127;}))return false;
    auto fields=response.substr(end+2);bool length_seen=false;
    while(!fields.empty()){
        const auto nl=fields.find("\r\n");if(nl==fields.npos)return false;
        const auto line=fields.substr(0,nl);fields.remove_prefix(nl+2);
        if(line.empty())return fields.empty();
        const auto colon=line.find(':');
        if(colon==line.npos||colon==0||!std::ranges::all_of(line,[](unsigned char ch){return ch>=32&&ch<127;}))return false;
        const auto name=line.substr(0,colon);
        const auto same=[](unsigned char a,unsigned char b){return (a>='A'&&a<='Z'?a+32:a)==b;};
        if(std::ranges::equal(name,std::string_view("transfer-encoding"),same))return false;
        if(std::ranges::equal(name,std::string_view("content-length"),same)){
            auto value=line.substr(colon+1);
            while(value.starts_with(' '))value.remove_prefix(1);
            while(value.ends_with(' '))value.remove_suffix(1);
            if(length_seen||value!="0")return false;
            length_seen=true;
        }
    }
    return false;
}

// Only the trusted, parsed owner plan can add the one runtime selection.
// The original metadata argv remains exact. The owner plan may enable only
// its pinned runtime and the sandbox's private ephemeral cookie-copy path.
inline std::vector<std::string> extractor_command(const Plan& plan,std::uint16_t port){
    const auto& executable=plan.interpreter.empty()?plan.program:plan.interpreter;
    std::vector<std::string> command{executable};
    if(!plan.interpreter.empty())command.insert(command.end(),{"-I","-B",plan.program});
    command.insert(command.end(),plan.arguments.begin(),plan.arguments.end()-2);
    if(!plan.node_runtime.empty())command.insert(command.end(),{"--js-runtimes","node:"+plan.node_runtime});
    if(!plan.cookie_file.empty())command.insert(command.end(),{"--cookies",std::string(cookie_scratch)});
    command.insert(command.end(),{"--proxy","http://127.0.0.1:"+std::to_string(port),"--",plan.arguments.back()});
    return command;
}

// Proxy request parsing is deliberately CONNECT-only. The listening socket
// lives in the fresh child network namespace; the broker opens only a pinned
// numeric IPv4 endpoint on port 443 in the original network namespace.
inline std::optional<std::string> connect_target(std::string_view header,const Pins& pins){
    if(header.size()>8192||!header.ends_with("\r\n\r\n")||header.find('\0')!=header.npos)return {};
    const auto end=header.find("\r\n");auto line=header.substr(0,end);
    if(!line.starts_with("CONNECT "))return {};
    line.remove_prefix(8);const auto space=line.find(' ');if(space==line.npos)return {};
    auto authority=line.substr(0,space),version=line.substr(space+1);
    if((version!="HTTP/1.1"&&version!="HTTP/1.0")||!authority.ends_with(":443"))return {};
    authority.remove_suffix(4);
    const auto pin=pins.find(authority);
    if(pin==pins.end())return {};
    // Reject malformed/bare newline headers and any body/pipelined request.
    for(auto fields=header.substr(end+2);!fields.empty();){
        auto nl=fields.find("\r\n");if(nl==fields.npos)return {};
        auto field=fields.substr(0,nl);fields.remove_prefix(nl+2);
        if(field.empty())return fields.empty()?std::optional<std::string>(pin->second):std::nullopt;
        auto colon=field.find(':');
        if(colon==field.npos||colon==0||!std::ranges::all_of(field,[](unsigned char c){return c>=0x20&&c<0x7f;}))return {};
    }
    return {};
}
}
}
