// Licensed under OSL-3.0. R125 pinned transfer fixture (injected transport only).
#include "mssv/native_live_hls_fetch.h"
#include <cassert>
using F=mssv::audio::NativeLiveHlsFetch;
using H=F::Hls;
using E=F::E;
using namespace std::chrono_literals;
int main(){
    constexpr std::string_view root="https://audio.example/live/root.m3u8";
    auto f=F::admit(root,"audio.example","93.184.216.34");assert(f);
    std::stop_source stop;auto deadline=[](){return F::Clock::now()+3s;};
    std::vector<std::string> calls;
    const auto request_check=[&](const mssv::NativeWebRequest& r,const mssv::NativeWebWrapper::Resolve& resolve,const std::atomic_bool* cancel){
        calls.push_back(r.url);assert(r.max_redirects==0&&r.capture_redirect&&r.method=="GET"&&r.timeout_ms>0&&cancel&&!cancel->load());
        assert(resolve("audio.example",443,"https")=="93.184.216.34");
        assert(!resolve("evil.example",443,"https")&&!resolve("audio.example",80,"http"));
    };
    std::string location="https://audio.example/live/next.m3u8";
    const F::Fetch manifest=[&](const auto& r,const auto& resolve,const auto* cancel){
        request_check(r,resolve,cancel);assert(r.max_body==H::manifest_limit);
        if(r.url==root)return mssv::NativeWebResponse{E::redirect,302,{},{},location};
        return mssv::NativeWebResponse{E::none,200,"#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXTINF:5,\na.ts\n","application/vnd.apple.mpegurl"};
    };
    assert(f->manifest(root,stop.get_token(),deadline(),manifest).error==E::none&&calls.size()==2);
    for(auto invalid:{"https://evil.example/live/next.m3u8","http://audio.example/live/next.m3u8",
        "https://audio.example/live/sub/next.m3u8","https://audio.example/live/next.m3u8?x=1",
        "https://audio.example/live/root.m3u8","https://audio.example/live/../next.m3u8"}){
        calls.clear();location=invalid;
        assert(f->manifest(root,stop.get_token(),deadline(),manifest).error==E::denied&&calls.size()==1);
    }
    std::string ts(376,'a');ts[0]=ts[188]=0x47;
    H::Segment spec{"https://audio.example/live/a.ts",{},12,0,5000,H::Container::mpeg_ts};
    bool dirty_redirect=false,fail_media=false;
    const F::Stream stream=[&](const auto& r,const auto& resolve,const auto* cancel,const auto& sink){
        request_check(r,resolve,cancel);
        if(r.url==spec.url){
            if(dirty_redirect)assert(sink({ts.data(),188}));
            return mssv::NativeWebResponse{E::redirect,307,{},{},"https://audio.example/live/b.ts"};
        }
        assert(r.url=="https://audio.example/live/b.ts");
        assert(sink({ts.data(),137})&&sink({ts.data()+137,ts.size()-137}));
        return fail_media?mssv::NativeWebResponse{E::network}:mssv::NativeWebResponse{E::none,200,{},"video/mp2t"};
    };
    calls.clear();auto r=f->segment(spec,false,stop.get_token(),deadline(),stream);
    assert(r.ok()&&!r.init.input&&r.media.bytes==ts.size()&&calls.size()==2);
    dirty_redirect=true;calls.clear();
    assert(f->segment(spec,false,stop.get_token(),deadline(),stream).error==E::denied&&calls.size()==1);
    dirty_redirect=false;fail_media=true;
    assert(!f->segment(spec,false,stop.get_token(),deadline(),stream).ok());
    auto bad=spec;bad.url="https://audio.example/else/a.ts";calls.clear();
    assert(f->segment(bad,false,stop.get_token(),deadline(),stream).error==E::denied&&calls.empty());
    const auto box=[](std::string_view type,std::string_view body){
        std::string b(4,'\0');b[3]=static_cast<char>(8+body.size());b+=type;b+=body;return b;
    };
    const auto init=box("ftyp","isom0000")+box("moov","test");
    const auto media=box("moof","test")+box("mdat","x");
    H::Segment mp4{"https://audio.example/live/a.m4s","https://audio.example/live/init.mp4",13,1,5000,H::Container::fragmented_mp4};
    const F::Stream fragments=[&](const auto& req,const auto& resolve,const auto* cancel,const auto& sink){
        request_check(req,resolve,cancel);
        const auto& bytes=req.url==mp4.init_url?init:media;
        assert(sink({bytes.data(),bytes.size()}));
        return mssv::NativeWebResponse{E::none,200,{},"audio/mp4"};
    };
    calls.clear();r=f->segment(mp4,true,stop.get_token(),deadline(),fragments);
    assert(r.ok()&&r.init.ok()&&r.media.ok()&&calls.size()==2&&calls[0]==mp4.init_url&&calls[1]==mp4.url);
    calls.clear();r=f->segment(mp4,false,stop.get_token(),deadline(),fragments);
    assert(r.ok()&&!r.init.input&&calls.size()==1&&calls[0]==mp4.url);
    auto denied=mp4;denied.url="https://evil.example/live/a.m4s";calls.clear();
    assert(f->segment(denied,true,stop.get_token(),deadline(),fragments).error==E::denied&&calls.empty());
    stop.request_stop();assert(f->segment(mp4,true,stop.get_token(),deadline(),fragments).error==E::cancelled&&calls.empty());
}
