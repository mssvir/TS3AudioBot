// Licensed under the Open Software License v. 3.0.
#include "mssv/playback_reactor.h"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace mssv;
constexpr auto p=AudioPlayoutClock::packet_ns;
void expect(bool v,const char* message){if(!v)throw std::runtime_error(message);}
struct Player {
    using Packet=NativePlaybackSession::Packet;
    using Step=NativePlaybackSession::Step;
    using Action=NativePlaybackSession::Action;
    bool paused=false;
    unsigned ticks=0, remaining=2;
    void pause() noexcept {paused=true;}
    void resume() noexcept {paused=false;}
    Step tick(std::uint64_t now,Packet& out) noexcept
    {
        ++ticks;out.size=0;Step step{};
        if(paused){step.action=Action::paused;return step;}
        if(!remaining){step.action=Action::completed;return step;}
        out.bytes[0]=static_cast<std::uint8_t>(remaining--);
        out.size=1;step.action=Action::packet;step.deadline_ns=now+p;return step;
    }
};
class Sink final:public AudioPacketSink {
public:
    Result result=Result::accepted;
    unsigned calls=0, accepted=0;
    Result send(std::span<const std::uint8_t>) noexcept override
    {++calls;if(result==Result::accepted)++accepted;return result;}
};
using Reactor=PlaybackReactor<Player,2>;
void check(const Reactor& r,Reactor::Token token,std::uint64_t position,std::uint64_t buffer,bool running)
{
    const auto s=r.playout(token);
    expect(s&&s->position_ns==position&&s->buffered_ns==buffer&&s->running==running,"playout snapshot mismatch");
}
void acceptance_and_lifecycle()
{
    Player a,b,c;Sink sa,sb,sc;Reactor r;
    sa.result=Sink::Result::would_block;
    const auto at=r.attach(a,sa,10*p),bt=r.attach(b,sb);
    expect(at&&bt&&r.run_ready(0),"attach and tick");
    check(r,*at,10*p,0,true);check(r,*bt,p,p,true);
    expect(r.notify_writable(*at,-1)&&r.run_ready(p/2),"blocked retry");
    expect(sa.calls==2&&a.ticks==1,"same packet held");
    check(r,*at,10*p,0,true);check(r,*bt,p,p/2,true);
    expect(r.pause(*at)&&r.run_ready(p),"pause and other stream");
    check(r,*at,10*p,0,false);check(r,*bt,2*p,p,true);
    sa.result=Sink::Result::accepted;
    expect(r.resume(*at)&&r.run_ready(p),"held acceptance");
    expect(sa.accepted==1&&a.ticks==1,"accepted exactly once");
    check(r,*at,11*p,p,true);
    expect(r.run_ready(2*p),"next packet and other completion");
    check(r,*at,12*p,p,true);check(r,*bt,2*p,0,false);
    expect(r.run_ready(3*p),"completion");check(r,*at,12*p,0,false);
    expect(!r.run_ready(2*p),"time regression rejected");check(r,*at,12*p,0,false);
    expect(r.detach(*at)&&!r.playout(*at),"detach invalidates snapshot");
    const auto ct=r.attach(c,sc,100*p);
    expect(ct&&ct->generation!=at->generation&&!r.playout(*at),"new generation");
    check(r,*ct,100*p,0,true);
    expect(r.playout(*ct)->accepted_packets==0,"seek resets attachment packet count");
    expect(r.run_ready(3*p),"seek offset acceptance");check(r,*ct,101*p,p,true);
    expect(r.playout(*ct)->accepted_packets==1,"packet count independent of seek offset");
}
void failure_paths()
{
    Player a,b,c;Sink sa,sb,sc;Reactor r;
    sa.result=Sink::Result::failed;
    sb.result=Sink::Result::would_block;
    const auto at=r.attach(a,sa),bt=r.attach(b,sb);
    expect(at&&bt&&r.run_ready(0),"dispatch failures");
    check(r,*at,0,0,false);check(r,*bt,0,0,true);
    expect(r.run_ready(Reactor::transport_timeout_ns),"timeout");
    check(r,*bt,0,0,false);
    expect(r.outcome(*bt)->error==ETIMEDOUT,"timeout preserved");
    expect(r.detach(*at),"detach failed");
    constexpr auto offset=std::numeric_limits<std::uint64_t>::max()-p+1;
    const auto ct=r.attach(c,sc,offset);
    expect(ct&&r.run_ready(Reactor::transport_timeout_ns),"overflow dispatch");
    expect(sc.calls==0&&r.outcome(*ct)->error==EOVERFLOW,"overflow before sink call");
    check(r,*ct,offset,0,false);
}
}
int main()
{
    try{acceptance_and_lifecycle();failure_paths();std::cout<<"playback reactor clock tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
