// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_mix_worker_sessions.h"
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using Sessions=mssv::PcmMixWorkerSessions<2,2,4,2>;
using Status=Sessions::Status;
using Frame=std::array<std::uint8_t,4>;
using namespace std::chrono_literals;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
constexpr Frame frame(std::int16_t l,std::int16_t r)
{
    const auto a=static_cast<std::uint16_t>(l),b=static_cast<std::uint16_t>(r);
    return {static_cast<std::uint8_t>(a),static_cast<std::uint8_t>(a>>8),
        static_cast<std::uint8_t>(b),static_cast<std::uint8_t>(b>>8)};
}
Sessions::Result take(Sessions& sessions,Sessions::Token token,std::span<std::uint8_t> out={})
{
    const auto until=std::chrono::steady_clock::now()+3s;
    do{
        (void)sessions.poll();
        if(auto r=sessions.take(token,out))return *r;
        std::this_thread::sleep_for(1ms);
    }while(std::chrono::steady_clock::now()<until);
    throw std::runtime_error("completion timeout");
}
void isolation()
{
    Sessions sessions;
    const auto a=sessions.begin(),b=sessions.begin();
    expect(a&&b&&!sessions.begin(),"bounded attachments");
    Frame input=frame(30000,-30000);
    expect(sessions.submit_push(*a,1,input),"first session");
    input.fill(0); // caller buffer is no longer borrowed
    expect(sessions.submit_push(*b,1,frame(100,-100)),"second session");
    expect(!sessions.submit_push(*a,2,frame(10000,-10000))&&!sessions.close(*a),
        "one outstanding operation and no premature teardown");
    expect(take(sessions,*b).status==Status::accepted&&take(sessions,*a).status==Status::accepted,
        "independent completions");
    expect(sessions.submit_push(*a,2,frame(10000,-10000))&&
        take(sessions,*a).status==Status::accepted,"second sender");
    expect(sessions.submit_push(*a,3,frame(1,1))&&take(sessions,*a).status==Status::capacity,
        "sender cap");
    expect(!sessions.submit_pull(*a,3)&&!sessions.submit_push(*a,0,input),"invalid admission");
    expect(sessions.submit_pull(*a,4)&&sessions.submit_pull(*b,4),"two pulls");
    Frame out{};
    expect(take(sessions,*b,out).bytes==4&&out==frame(100,-100),"session B unaffected");
    // A ready pull is retained until its complete bytes can be copied.
    (void)sessions.poll();
    expect(!sessions.take(*a,std::span{out}.first(3))&&!sessions.close(*a),
        "short output retains operation");
    const auto a_result=take(sessions,*a,out);
    expect(a_result.status==Status::pulled&&a_result.bytes==4&&out==frame(32767,-32768),
        "session A saturation and copied input");
    expect(sessions.submit_pull(*a,4)&&take(sessions,*a,out).bytes==0,"drained");
    expect(sessions.close(*a)&&!sessions.submit_pull(*a,4),"closed token");
    const auto c=sessions.begin();
    expect(c&&c->slot==a->slot&&c->generation!=a->generation&&!sessions.close(*a),
        "stale generation invalid");
    expect(sessions.submit_pull(*c,4)&&take(sessions,*c,out).bytes==0,"reuse clears PCM");
    expect(sessions.close(*c)&&sessions.close(*b),"close both");
}
void backpressure_and_shutdown()
{
    Sessions sessions;
    const auto a=sessions.begin();
    expect(a.has_value(),"begin");
    const std::array<std::uint8_t,16> pcm{};
    expect(sessions.submit_push(*a,1,pcm)&&take(sessions,*a).bytes==pcm.size(),"fill ring");
    expect(sessions.submit_push(*a,1,frame(7,-7))&&take(sessions,*a).status==Status::full,
        "whole input rejected on overflow");
    std::array<std::uint8_t,16> out{};
    expect(sessions.submit_pull(*a,out.size())&&take(sessions,*a,out).bytes==out.size()&&out==pcm,
        "prior data retained");
    expect(sessions.submit_push(*a,1,frame(8,-8)),"outstanding at destruction");
    // Destructor joins its private pool before destroying slot data.
}
}
int main()
{
    try{isolation();backpressure_and_shutdown();std::cout<<"PCM mix worker sessions tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
