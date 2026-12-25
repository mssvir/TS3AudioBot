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
template<class S>
typename S::Result take(S& sessions,typename S::Token token,std::span<std::uint8_t> out={})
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
void managed_policy()
{
    using Managed=mssv::PcmMixWorkerSessions<2,2,8192,2,true>;
    using State=Managed::Status;
    Managed sessions;
    const auto a=sessions.begin(),b=sessions.begin();
    expect(a&&b,"managed sessions");
    std::array<std::uint8_t,32764> initial{};
    expect(sessions.submit_push(*a,1,initial)&&take(sessions,*a).bytes==initial.size(),"managed fill");
    std::array<std::uint8_t,8> tail{1,2,3,4,5,6,7,8};
    expect(sessions.submit_push(*a,1,tail),"managed tail admission");
    expect(!sessions.remove_sender(*a,1),"departure blocked during outstanding operation");
    const auto partial=take(sessions,*a);
    expect(partial.status==State::accepted&&partial.bytes==4,"exact partial acceptance");
    expect(sessions.submit_push(*a,2,frame(7,-7))&&take(sessions,*a).status==State::accepted,"second sender");
    expect(sessions.submit_push(*b,1,frame(9,-9))&&take(sessions,*b).status==State::accepted,"independent session");
    std::array<std::uint8_t,32768> out{};
    expect(sessions.submit_pull(*a,8192)&&take(sessions,*a,out).bytes==4096,"multi-producer read cap");
    expect(sessions.remove_sender(*a,2)&&!sessions.remove_sender(*a,2),"serialized departure");
    expect(sessions.submit_pull(*a,out.size())&&take(sessions,*a,out).bytes==28672,"single producer remaining bytes");
    expect(std::equal(tail.begin(),tail.begin()+4,out.begin()+28668),"only accepted prefix retained");
    expect(sessions.submit_pull(*b,4)&&take(sessions,*b,out).bytes==4&&std::equal(out.begin(),out.begin()+4,frame(9,-9).begin()),"other session intact");
    std::array<std::uint8_t,32772> oversized{};
    oversized[32767]=0x23;oversized[32768]=0x7f;
    expect(sessions.submit_push(*a,1,oversized),"oversize managed prefix admission");
    oversized.fill(0);
    expect(take(sessions,*a).bytes==32768,"bounded copy of oversized prefix");
    expect(sessions.submit_pull(*a,out.size())&&take(sessions,*a,out).bytes==32768&&out.back()==0x23,"retained prefix copied at admission");
    expect(sessions.submit_pull(*a,4)&&take(sessions,*a,out).bytes==0,"oversize suffix not queued");
    expect(!sessions.submit_push(*a,1,std::span{oversized}.first(32771)),"misaligned oversized input rejected");
    expect(sessions.close(*a)&&sessions.close(*b),"managed close");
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
    try{isolation();backpressure_and_shutdown();managed_policy();std::cout<<"PCM mix worker sessions tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
