// Licensed under OSL-3.0. Offline remote media policy and descriptor fixtures.
#include "mssv/native_remote_media.h"
#include <cassert>
#include <sys/stat.h>
using namespace mssv;
using namespace mssv::audio;
using namespace std::chrono_literals;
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
}
