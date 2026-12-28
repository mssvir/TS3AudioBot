// Licensed under OSL-3.0. Offline HLS policy and sealed descriptor fixture.
#include "mssv/native_hls_media.h"
#include <cassert>
#include <sys/stat.h>
using namespace mssv;
using namespace mssv::audio;
using namespace std::chrono_literals;
int main(){
    using Hls=NativeHlsMedia;
    using E=NativeWebError;
    constexpr std::string_view root="https://audio.example/vod/index.m3u8";
    constexpr std::string_view a="https://audio.example/vod/a.ts",b="https://audio.example/vod/sub/b.ts";
    const std::string manifest="#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:5\n"
        "#EXT-X-MEDIA-SEQUENCE:7\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXTINF:4.125,\na.ts\n"
        "#EXTINF:5,\nsub/b.ts\n#EXT-X-ENDLIST\n";
    auto hls=Hls::admit_profile("hls https://audio.example/vod/index.m3u8 audio.example 93.184.216.34");
    assert(hls);
    assert(!Hls::admit_profile("hls https://audio.example/vod/index.m3u8 audio.example 127.0.0.1"));
    assert(!Hls::admit_profile("hls https://audio.example/vod/index.m3u8?x=1 audio.example 93.184.216.34"));
    assert(!Hls::admit_profile("hls https://audio.example/vod/index.m3u8 audio.example 93.184.216.34 extra"));
    auto plan=hls->parse(manifest);
    assert(plan&&plan->duration_ms==9125&&plan->segments.size()==2);
    assert(plan->segments[0].url==a&&plan->segments[0].sequence==7&&plan->segments[0].duration_ms==4125);
    assert(plan->segments[1].url==b&&plan->segments[1].sequence==8);
    for(auto invalid:{"../a.ts","/a.ts","//evil.example/a.ts","https://evil.example/a.ts",
        "https://audio.example/vod/a.ts","%2e%2e/a.ts","a.ts?x=1","a.ts#x","a.mp4","a\\b.ts"}){
        auto bad=manifest;bad.replace(bad.find("a.ts"),4,invalid);assert(!hls->parse(bad));
    }
    for(auto tag:{"#EXT-X-KEY:METHOD=AES-128,URI=\"key\"","#EXT-X-MAP:URI=\"init\"",
        "#EXT-X-STREAM-INF:BANDWIDTH=64000","#EXT-X-BYTERANGE:188","#EXT-X-DISCONTINUITY",
        "#EXT-X-MEDIA-SEQUENCE:8","#EXT-X-DEFINE:NAME=\"x\",VALUE=\"y\""}){
        auto bad=manifest;bad.insert(bad.find("#EXTINF:"),std::string(tag)+"\n");assert(!hls->parse(bad));
    }
    assert(!hls->parse(manifest.substr(0,manifest.find("#EXT-X-ENDLIST"))));
    assert(!hls->parse(std::string(Hls::manifest_limit+1,'x')));
    auto argv=ffmpeg_hls_ts_pipe_args();
    assert(std::ranges::find(argv,"mpegts")!=argv.end()&&std::ranges::find(argv,"pipe:0")!=argv.end());
    assert(std::ranges::find(argv,"pipe")!=argv.end()&&std::ranges::find(argv,"https")==argv.end());
    std::string ts_a(188,'a'),ts_b(376,'b');ts_a[0]=ts_b[0]=ts_b[188]=0x47;
    std::vector<std::string> calls;
    auto manifest_response=manifest;
    NativeWebResponse segment_b{E::none,200,ts_b,"video/mp2t"};
    const Hls::Fetch fetch=[&](const NativeWebRequest& req,const NativeWebWrapper::Resolve& resolve,
        const std::atomic_bool* cancel){
        calls.push_back(req.url);
        assert(req.max_redirects==0&&req.method=="GET"&&req.headers.empty()&&req.timeout_ms>0&&req.timeout_ms<=15000);
        assert(resolve("audio.example",443,"https")=="93.184.216.34");
        assert(!resolve("evil.example",443,"https")&&!resolve("audio.example",80,"http"));
        assert(cancel&&!cancel->load());
        if(req.url==root){assert(req.max_body==Hls::manifest_limit);return NativeWebResponse{E::none,200,manifest_response,"application/vnd.apple.mpegurl"};}
        assert(req.max_body<=Hls::segment_limit);
        if(req.url==a)return NativeWebResponse{E::none,200,ts_a,"video/mp2t"};
        assert(req.url==b);return segment_b;
    };
    const auto deadline=[](){return Hls::Clock::now()+3s;};
    std::stop_source stop;
    auto result=hls->prepare(stop.get_token(),deadline(),fetch);
    assert(result.ok()&&calls.size()==3&&calls[0]==root&&calls[1]==a&&calls[2]==b);
    struct stat status{};assert(fstat(result.input.get(),&status)==0&&S_ISREG(status.st_mode)&&status.st_size==564);
    assert((fcntl(result.input.get(),F_GETFL)&O_ACCMODE)==O_RDONLY);
    assert(fcntl(result.input.get(),F_GETFD)&FD_CLOEXEC);
    const auto seals=fcntl(result.input.get(),F_GET_SEALS);
    assert(seals>=0&&(seals&F_SEAL_WRITE));
    std::string bytes(564,'\0');assert(read(result.input.get(),bytes.data(),bytes.size())==564&&bytes==ts_a+ts_b);
    calls.clear();manifest_response=manifest;manifest_response.replace(manifest_response.find("sub/b.ts"),8,"../b.ts");
    auto denied=hls->prepare(stop.get_token(),deadline(),fetch);
    assert(!denied.input&&denied.error==E::invalid&&calls.size()==1);
    manifest_response=manifest;calls.clear();segment_b={E::redirect,302};
    assert(hls->prepare(stop.get_token(),deadline(),fetch).error==E::redirect&&calls.size()==3);
    segment_b={E::none,200,std::string(188,'x'),"video/mp2t"};
    assert(hls->prepare(stop.get_token(),deadline(),fetch).error==E::invalid);
    segment_b={E::none,200,std::string(Hls::segment_limit+1,'x'),"video/mp2t"};
    assert(hls->prepare(stop.get_token(),deadline(),fetch).error==E::too_large);
    calls.clear();assert(hls->prepare(stop.get_token(),Hls::Clock::now(),fetch).error==E::timeout&&calls.empty());
    stop.request_stop();assert(hls->prepare(stop.get_token(),deadline(),fetch).error==E::cancelled&&calls.empty());
}
