// Licensed under OSL-3.0. Offline remote media policy and descriptor fixtures.
#include "mssv/native_remote_media.h"
#include <cassert>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
using namespace mssv;
using namespace mssv::audio;
using namespace std::chrono_literals;
namespace {
template<class Request>
NativeWebResponse loopback_http(std::string response,Request request){
    FfmpegDescriptor listener(socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0));assert(listener);
    sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    assert(bind(listener.get(),reinterpret_cast<const sockaddr*>(&local),sizeof local)==0&&listen(listener.get(),1)==0);
    socklen_t address_size=sizeof local;assert(getsockname(listener.get(),reinterpret_cast<sockaddr*>(&local),&address_size)==0);
    std::jthread peer([&]{
        pollfd ready{listener.get(),POLLIN,0};assert(poll(&ready,1,3000)==1);
        FfmpegDescriptor client(accept4(listener.get(),nullptr,nullptr,SOCK_CLOEXEC));assert(client);
        timeval timeout{2,0};assert(setsockopt(client.get(),SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout)==0);
        std::string header;
        while(header.find("\r\n\r\n")==header.npos){
            std::array<char,1024> buffer{};const auto n=recv(client.get(),buffer.data(),buffer.size(),0);
            assert(n>0&&header.size()+static_cast<std::size_t>(n)<=8192);header.append(buffer.data(),static_cast<std::size_t>(n));
        }
        assert(header.starts_with("GET /fixture HTTP/"));
        for(std::size_t offset=0;offset<response.size();){
            const auto sent=send(client.get(),response.data()+offset,response.size()-offset,MSG_NOSIGNAL);
            if(sent<0&&errno==EINTR)continue;
            if(sent<=0)break;
            offset+=static_cast<std::size_t>(sent);
        }
    });
    return request(ntohs(local.sin_port));
}
void stream_fixture(){
    using E=NativeWebError;
    assert(curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK);
    std::string received;
    std::size_t cap=32;
    const auto request=[&](unsigned port){
        NativeWebRequest req{};req.url="http://127.0.0.1:"+std::to_string(port)+"/fixture";
        req.max_redirects=0;req.capture_redirect=true;req.max_body=cap;req.timeout_ms=2000;
        const NativeWebWrapper::Resolve resolve=[&](auto host,auto number,auto scheme)->std::optional<std::string>{
            if(host!="127.0.0.1"||number!=port||scheme!="http")return {};
            return "127.0.0.1";
        };
        return NativeWebWrapper::send_stream(req,resolve,nullptr,[&](std::span<const char> bytes){
            received.append(bytes.data(),bytes.size());return true;
        });
    };
    auto response=loopback_http("HTTP/1.1 200 OK\r\nContent-Type: audio/mp4\r\nContent-Length: 7\r\nConnection: close\r\n\r\nfixture",request);
    assert(response.error==E::none&&response.body.empty()&&received=="fixture");
    received.clear();
    response=loopback_http("HTTP/1.1 302 Found\r\nLocation: /another\r\nContent-Length: 7\r\nConnection: close\r\n\r\nfixture",request);
    assert(response.error==E::redirect&&response.redirect_location&&response.body.empty()&&received.empty());
    cap=4;
    response=loopback_http("HTTP/1.1 200 OK\r\nContent-Length: 7\r\nConnection: close\r\n\r\nfixture",request);
    assert(response.error==E::too_large&&received.size()<=cap);
    curl_global_cleanup();
}
}
int main(){
    using Media=NativeRemoteMedia;
    using E=NativeWebError;
    constexpr std::string_view url="https://audio.example/music/test.wav";
    constexpr std::string_view host="audio.example",ip="93.184.216.34";
    auto media=Media::admit(url,host,ip);assert(media);
    auto profile=Media::admit_profile("remote https://audio.example/music/test.wav audio.example 93.184.216.34");
    assert(profile&&profile->format()==FfmpegFileFormat::wav);
    for(auto invalid:{"remote", "remote https://audio.example/test.wav audio.example",
        "remote https://audio.example/test.wav audio.example 93.184.216.34 extra",
        "remote https://audio.example/test.wav  audio.example 93.184.216.34",
        "remote https://audio.example/test.wav audio.example 127.0.0.1",
        "remote https://audio.example/test.wav audio.example 93.184.216.34 ",
        "remote https://audio.example/test.wav audio.example 93.184.216.34\n",
        "https://audio.example/test.wav"})
        assert(!Media::admit_profile(invalid));
    for(auto invalid:{"http://audio.example/music/test.wav","https://audio.example.evil/test.wav",
        "https://audio.example@evil.example/test.wav","https://audio.example:443/test.wav",
        "https://audio.example/../test.wav","https://audio.example/%2e%2e/test.wav",
        "https://audio.example/test.wav?token=secret","https://audio.example/test.m3u8"})
        assert(!Media::admit(invalid,host,ip));
    for(auto invalid:{"127.0.0.1","10.0.0.1","169.254.169.254","100.64.0.1",
        "192.168.0.1","198.18.0.1","203.0.113.1","::1","224.0.0.1"})
        assert(!Media::admit(url,host,invalid));
    assert(!Media::admit(url,"audio.example.","93.184.216.34"));
    assert(!Media::admit("https://127.0.0.1/test.wav","127.0.0.1",ip));
    std::stop_source stop;
    unsigned calls=0;
    NativeWebResponse reply{E::none,200,"RIFFxxxxWAVEfixture","audio/wav"};
    const Media::Fetch fetch=[&](const NativeWebRequest& request,const NativeWebWrapper::Resolve& resolve,
        const std::atomic_bool* cancel){
        ++calls;
        assert(request.url==url&&request.method=="GET"&&request.max_redirects==0&&
            request.headers.empty()&&request.body.empty()&&request.max_body==Media::max_bytes);
        assert(request.timeout_ms>0&&request.timeout_ms<=15000&&cancel&&!cancel->load());
        assert(resolve(host,443,"https")==ip);
        assert(!resolve(host,80,"https")&&!resolve(host,443,"http")&&!resolve("other.example",443,"https"));
        return reply;
    };
    const auto deadline=[](){return Media::Clock::now()+3s;};
    assert(media->prepare("https://audio.example/other.wav",stop.get_token(),deadline(),fetch).error==E::denied&&calls==0);
    assert(media->prepare(url,stop.get_token(),Media::Clock::now(),fetch).error==E::timeout&&calls==0);
    auto result=profile->prepare(stop.get_token(),deadline(),fetch);
    assert(result.ok()&&result.format==FfmpegFileFormat::wav&&calls==1);
    struct stat status{};
    assert(fstat(result.input.get(),&status)==0&&S_ISREG(status.st_mode));
    assert((fcntl(result.input.get(),F_GETFL)&O_ACCMODE)==O_RDONLY);
    assert(fcntl(result.input.get(),F_GETFD)&FD_CLOEXEC);
    const auto seals=fcntl(result.input.get(),F_GET_SEALS);
    assert(seals>=0&&(seals&(F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL))==
        (F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_SEAL));
    char bytes[32]{};
    const auto count=read(result.input.get(),bytes,sizeof bytes);
    assert(count==static_cast<ssize_t>(reply.body.size())&&std::string_view(bytes,static_cast<std::size_t>(count))==reply.body);
    reply.status=206;
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::status);
    reply.status=200;reply.content_type="text/html";
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::invalid);
    reply.content_type="audio/wav";reply.body="not a wave";
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::invalid);
    reply.body.assign(Media::max_bytes+1,'x');
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::too_large);
    reply={E::redirect,302};
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::redirect);
    std::stop_source during;
    const auto cancelled=media->prepare(url,during.get_token(),deadline(),
        [&](const auto&,const auto&,const auto* cancel){
            assert(!cancel->load());during.request_stop();assert(cancel->load());
            return NativeWebResponse{E::none,200,"RIFFxxxxWAVEfixture","audio/wav"};
        });
    assert(cancelled.error==E::cancelled&&!cancelled.input);
    stop.request_stop();
    const auto previous=calls;
    assert(media->prepare(url,stop.get_token(),deadline(),fetch).error==E::cancelled&&calls==previous);
    stream_fixture();
}
