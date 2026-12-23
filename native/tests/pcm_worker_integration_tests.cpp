// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_client_mixer.h"
#include "mssv/shared_worker_pool.h"

#include <array>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
using namespace mssv;
using namespace std::chrono_literals;
using Frame=std::array<std::uint8_t,4>;
using Mixer=PcmClientMixer<2,4>;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
constexpr Frame frame(std::int16_t l,std::int16_t r)
{
    const auto a=static_cast<std::uint16_t>(l),b=static_cast<std::uint16_t>(r);
    return {static_cast<std::uint8_t>(a),static_cast<std::uint8_t>(a>>8),
        static_cast<std::uint8_t>(b),static_cast<std::uint8_t>(b>>8)};
}
struct Work {
    Mixer mixer;
    Frame a{},b{},out{};
    bool good=false;
    std::atomic<unsigned>* entered=nullptr;
    std::atomic<bool>* release=nullptr;
};
void mix(void* ptr,std::stop_token stop) noexcept
{
    auto& w=*static_cast<Work*>(ptr);
    ++*w.entered;
    while(!w.release->load()&&!stop.stop_requested()) std::this_thread::sleep_for(1ms);
    if(stop.stop_requested()) return;
    w.good=w.mixer.push(1,w.a)==Mixer::Input::accepted &&
        w.mixer.push(2,w.b)==Mixer::Input::accepted && w.mixer.pull(w.out)==4;
}
template<class P> bool await(P p)
{
    const auto end=std::chrono::steady_clock::now()+3s;
    while(!p()){
        if(std::chrono::steady_clock::now()>=end)return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
void independent_mixes()
{
    std::atomic<unsigned> entered=0;
    std::atomic<bool> release=false;
    // Each work object owns a different mixer. The serialized owner does
    // not access a mixer until its completion is collected.
    Work a,b,c;
    for(auto* w:{&a,&b,&c}){w->entered=&entered;w->release=&release;}
    a.a=frame(30000,-30000);a.b=frame(10000,-10000);
    b.a=frame(1000,-1000);b.b=frame(-200,200);
    c.a=frame(20,-20);c.b=frame(40,-40);
    SharedWorkerPool<2,2> pool;
    expect(pool.submit({1,mix,&a})&&pool.submit({2,mix,&b}),"independent jobs accepted");
    expect(await([&]{return entered==2;}),"both jobs entered");
    expect(!pool.submit({3,mix,&c}),"bounded outstanding capacity");
    release=true;
    std::array<bool,3> seen{};
    for(unsigned n=0;n<2;++n){
        std::optional<WorkerCompletion> item;
        expect(await([&]{item=pool.take();return item.has_value();}),"completion");
        expect(item->token>=1&&item->token<=2&&!seen[item->token]&&
            item->state==WorkerCompletionState::finished,"unique completion");
        seen[item->token]=true;
        const auto& w=item->token==1?a:b;
        const auto expected=item->token==1?frame(32767,-32768):frame(800,-800);
        expect(w.good&&w.out==expected,"exact isolated mixed PCM");
    }
    expect(pool.submit({3,mix,&c}),"capacity released");
    std::optional<WorkerCompletion> item;
    expect(await([&]{item=pool.take();return item.has_value();})&&item->token==3&&
        item->state==WorkerCompletionState::finished&&c.good&&c.out==frame(60,-60),"third mix after admission");
    pool.shutdown();
    expect(!pool.take()&&!pool.submit({4,mix,&a}),"closed pool");
}
}
int main()
{
    try { independent_mixes(); std::cout << "PCM worker integration tests: ok\n"; return 0; }
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
