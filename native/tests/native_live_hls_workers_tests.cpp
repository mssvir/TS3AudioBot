// Licensed under OSL-3.0. R125 shared worker/credit fixture; no real network.
#include "mssv/native_live_hls_workers.h"
#include <cassert>
using W=mssv::audio::NativeLiveHlsWorkers<1,2,1,4>;
using S=W::Schedule;
using E=W::E;
using namespace std::chrono_literals;
int main(){
    std::atomic_uint wakes{0};
    W w([](void* context)noexcept{++*static_cast<std::atomic_uint*>(context);},&wakes);
    const W::Fetcher::Fetch fetch=[](const auto& req,const auto& resolve,const auto* cancel){
        assert(req.max_redirects==0&&cancel&&!cancel->load());
        assert(resolve(req.url.starts_with("https://a.example/")?"a.example":"b.example",443,"https"));
        return mssv::NativeWebResponse{E::none,200,"#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXTINF:5,\na.ts\n","application/vnd.apple.mpegurl"};
    };
    constexpr std::string_view a="https://a.example/live/root.m3u8",b="https://b.example/live/root.m3u8";
    auto one=w.admit(a,"a.example","93.184.216.34",1,fetch);
    auto two=w.admit(a,"a.example","93.184.216.34",2,fetch);
    auto other=w.admit(b,"b.example","1.1.1.1",3,fetch);
    assert(one&&two&&other);
    const auto job=[](std::uint64_t epoch,std::uint64_t id,std::string_view url){
        return S::Job{{epoch,id},S::Kind::manifest,std::string(url),{},10000};
    };
    const auto deadline=[](){return W::Clock::now()+10s;};
    assert(w.submit(*one,job(1,1,a),false,deadline()));
    assert(w.submit(*two,job(2,1,a),false,deadline()));
    assert(w.submit(*other,job(3,1,b),false,deadline()));
    assert(!w.can_submit(*one)&&w.service(W::Clock::now())&&w.credits_used()==2);
    const auto wait=[&](W::Handle h){
        const auto until=W::Clock::now()+3s;
        while(!w.ready(h)&&W::Clock::now()<until){assert(w.service(W::Clock::now()));std::this_thread::yield();}
        assert(w.ready(h));
    };
    wait(*one);wait(*other);
    assert(!w.ready(*two)&&w.credits_used()==2);
    auto r=w.take(*one);assert(r&&r->error==E::none&&w.credits_used()==2);
    assert(w.service(W::Clock::now())&&!w.ready(*two)); // lease holds credit
    const auto token=r->token;r.reset();
    assert(w.release(*one,token)&&w.service(W::Clock::now()));
    wait(*two);
    r=w.take(*two);assert(r&&r->error==E::none);
    const auto token2=r->token;r.reset();assert(w.release(*two,token2));
    r=w.take(*other);assert(r&&r->error==E::none);
    const auto token3=r->token;r.reset();assert(w.release(*other,token3)&&w.credits_used()==0);
    assert(w.submit(*one,job(1,2,a),false,deadline()));
    assert(w.cancel(*one,{1,2})&&w.ready(*one)&&w.credits_used()==0);
    r=w.take(*one);assert(r&&r->error==E::cancelled);
    const auto token4=r->token;r.reset();
    assert(w.retire(*one)&&!w.can_submit(*one)&&w.release(*one,token4)&&!w.can_submit(*one));
    auto replacement=w.admit(a,"a.example","93.184.216.34",4,fetch);
    assert(replacement&&*replacement!=*one&&!w.submit(*one,job(1,3,a),false,deadline()));
    assert(w.submit(*replacement,job(4,1,a),false,W::Clock::now()));
    assert(w.service(W::Clock::now())&&w.ready(*replacement));
    r=w.take(*replacement);assert(r&&r->error==E::timeout&&w.credits_used()==0);
    const auto token5=r->token;r.reset();assert(w.release(*replacement,token5));
    assert(wakes.load()>0);w.shutdown();
}
