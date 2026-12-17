// Licensed under the Open Software License v. 3.0.
#include "mssv/shared_worker_pool.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
using namespace mssv;
using namespace std::chrono_literals;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
struct Gate {std::atomic<unsigned> entered=0;std::atomic<bool> release=false;};
void blocked(void* p,std::stop_token stop) noexcept
{
    auto& gate=*static_cast<Gate*>(p);
    ++gate.entered;
    while(!gate.release.load()&&!stop.stop_requested())std::this_thread::sleep_for(1ms);
}
template<class Predicate> bool await(Predicate predicate)
{
    const auto end=std::chrono::steady_clock::now()+3s;
    while(!predicate()){
        if(std::chrono::steady_clock::now()>=end)return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
void parallel_and_bounded()
{
    Gate gate;SharedWorkerPool<2,3> pool;
    expect(!pool.submit({})&&pool.submit({1,blocked,&gate})&&pool.submit({2,blocked,&gate}),"submit two jobs");
    expect(await([&]{return gate.entered==2;}),"two workers progress concurrently");
    expect(!pool.submit({1,blocked,&gate})&&pool.submit({3,blocked,&gate})&&
        !pool.submit({4,blocked,&gate}),"duplicate and capacity rejection");
    expect(!pool.take(),"running jobs not completed");
    gate.release=true;
    expect(await([&]{return gate.entered==3;}),"queued job executes");
    std::array<bool,4> seen{};
    for(unsigned n=0;n<3;++n){
        std::optional<WorkerCompletion> item;
        expect(await([&]{item=pool.take();return item.has_value();}),"completion available");
        expect(item->token>=1&&item->token<=3&&!seen[item->token]&&
            item->state==WorkerCompletionState::finished,"unique completion");
        seen[item->token]=true;
    }
    expect(pool.submit({1,blocked,&gate}),"token reusable after collection");
    std::optional<WorkerCompletion> item;
    expect(await([&]{item=pool.take();return item.has_value();})&&item->token==1,"reused completion");
    pool.shutdown();expect(!pool.submit({5,blocked,&gate}),"closed rejects work");
}
void cancel_queued()
{
    Gate gate;SharedWorkerPool<1,2> pool;
    expect(pool.submit({10,blocked,&gate})&&await([&]{return gate.entered==1;}),"running job");
    expect(pool.submit({11,blocked,&gate}),"queued job");
    pool.shutdown();pool.shutdown();
    expect(gate.entered==1,"queued job not run during shutdown");
    bool finished=false,cancelled=false;
    for(unsigned n=0;n<2;++n){
        const auto item=pool.take();expect(item.has_value(),"shutdown completion");
        if(item->token==10)finished=item->state==WorkerCompletionState::finished;
        if(item->token==11)cancelled=item->state==WorkerCompletionState::cancelled;
    }
    expect(finished&&cancelled&&!pool.take(),"shutdown completion states");
}
}
int main(){try{parallel_and_bounded();cancel_queued();std::cout<<"shared worker pool tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
