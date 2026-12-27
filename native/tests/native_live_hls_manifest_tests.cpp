// Licensed under OSL-3.0. Offline R125 playlist admission fixtures.
#include "mssv/native_live_hls_manifest.h"
#include <cassert>
using H=mssv::audio::NativeLiveHlsManifest;
int main(){
    constexpr std::string_view root="https://audio.example/live/index.m3u8";
    constexpr std::string_view child="https://audio.example/live/sub/media.m3u8";
    const auto h=H::admit(root,"audio.example","93.184.216.34");
    assert(h&&!H::admit(root,"audio.example","127.0.0.1"));
    const std::string master="#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.2\"\nsub/media.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=128000,AVERAGE-BANDWIDTH=96000\nhigh.m3u8\n";
    auto m=h->parse(root,master);
    assert(m&&m->variants.size()==2&&m->segments.empty()&&m->variants[0].url==child&&m->variants[0].bandwidth==64000);
    const std::string prefix="#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:100\n#EXT-X-DISCONTINUITY-SEQUENCE:7\n";
    const std::string ts=prefix+"#EXTINF:4.125,\na.ts\n#EXT-X-DISCONTINUITY\n#EXTINF:5,\nb.ts\n";
    auto p=h->parse(child,ts);
    assert(p&&!p->end&&p->segments.size()==2&&p->target_seconds==5);
    assert(p->segments[0].sequence==100&&p->segments[0].discontinuity==7&&p->segments[0].duration_ms==4125);
    assert(p->segments[0].url=="https://audio.example/live/sub/a.ts");
    assert(p->segments[1].sequence==101&&p->segments[1].discontinuity==8);
    const auto mp4=prefix+"#EXT-X-MAP:URI=\"init.mp4\"\n#EXTINF:4,\na.m4s\n#EXT-X-DISCONTINUITY\n#EXT-X-MAP:URI=\"init2.mp4\"\n#EXTINF:5,\nb.m4s\n#EXT-X-ENDLIST\n";
    p=h->parse(child,mp4);
    assert(p&&p->end&&p->segments[0].container==H::Container::fragmented_mp4&&p->segments[1].discontinuity==8);
    assert(p->segments[1].init_url=="https://audio.example/live/sub/init2.mp4");
    for(auto uri:{"../a.ts","/a.ts","https://evil.example/a.ts","%2e%2e/a.ts","a.ts?x=1","a.ts#x","a.m4s"}){
        auto bad=ts;bad.replace(bad.find("a.ts"),4,uri);assert(!h->parse(child,bad));
    }
    for(auto tag:{"#EXT-X-KEY:METHOD=AES-128,URI=\"key\"","#EXT-X-BYTERANGE:188","#EXT-X-MEDIA-SEQUENCE:99","#EXT-X-DISCONTINUITY-SEQUENCE:8"}){
        assert(!h->parse(child,ts+tag+"\n"));
    }
    assert(!h->parse(child,ts+"#EXT-X-DISCONTINUITY\n"));
    assert(!h->parse(child,ts+"#EXT-X-MAP:URI=\"init.mp4\"\n"));
    assert(!h->parse(child,prefix+"#EXTINF:4,\na.m4s\n"));
    assert(!h->parse(child,prefix+"#EXT-X-MAP:URI=\"init.mp4\"\n#EXTINF:4,\na.m4s\n#EXT-X-MAP:URI=\"changed.mp4\"\n#EXTINF:4,\nb.m4s\n"));
    assert(!h->parse(root,master+"#EXT-X-STREAM-INF:BANDWIDTH=1,AUDIO=\"external\"\nother.m3u8\n"));
    assert(!h->parse(root,master+"#EXT-X-TARGETDURATION:5\n"));
    assert(!h->parse("https://audio.example/else/index.m3u8",ts));
    assert(!h->parse(child,std::string(H::manifest_limit+1,'a')));
    assert(!h->parse(child,"#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:18446744073709551615\n#EXTINF:5,\na.ts\n"));
    std::string large=prefix;
    for(std::size_t i=0;i<=H::segment_limit;++i)large+="#EXTINF:5,\na.ts\n";
    assert(!h->parse(child,large));
}
