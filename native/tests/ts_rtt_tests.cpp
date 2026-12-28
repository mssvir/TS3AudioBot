#include "mssv/ts_rtt.h"
#include "mssv/ts_reconnect_schedule.h"
#include "mssv/ts_reconnect_config.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void estimator(){
    RttEstimator r;
    expect(r.timeout_us()==1000000,"initial");
    expect(r.sample(200000)&&r.smoothed_us()==900000&&r.variation_us()==175000&&r.timeout_us()==1600000,"first");
    expect(r.sample(100000)&&r.smoothed_us()==800000&&r.variation_us()==306250&&r.timeout_us()==2025000,"second");
    r.backoff();expect(r.timeout_us()==1000000,"legacy maximum after retry");
    expect(!r.sample(30000001)&&r.timeout_us()==1000000,"bounded sample");
    r.reset();expect(r.variation_us()==0&&r.smoothed_us()==1000000,"reset");
}
void ping_probe(){
    const auto flag=static_cast<std::uint8_t>(Flag::unencrypted);
    DatagramView ping{{0x1234,0,Type::ping,flag},{},{},{}};
    const auto echo=make_pong_payload(ping);
    expect(echo&&*echo==std::array<std::uint8_t,2>{0x12,0x34},"ping echo");
    ping.payload=*echo;
    expect(!make_pong_payload(ping),"nonempty ping");
    ping.payload={};ping.header.flags=0;
    expect(!make_pong_payload(ping),"ping flags");
    const std::array<std::uint8_t,3> extra{0x12,0x34,0};
    DatagramView pong{{7,0,Type::pong,flag},{},{},*echo};
    PingProbe probe;
    expect(!probe.observe_pong(pong,0)&&probe.record_sent({0x1234,0},1000),"new sent ping");
    expect(!probe.record_sent({0x1234,0},1001)&&probe.pending(),"no duplicate sent timestamp");
    expect(!probe.observe_pong(pong,999)&&probe.pending(),"clock regression");
    pong.payload=extra;
    expect(!probe.observe_pong(pong,1010)&&probe.pending(),"strict pong size");
    pong.payload=*echo;pong.header.type=Type::ack;
    expect(!probe.observe_pong(pong,1020)&&probe.pending(),"wrong type");
    pong.header.type=Type::pong;pong.header.flags=0;
    expect(!probe.observe_pong(pong,1020)&&probe.pending(),"wrong flags");
    pong.header.flags=flag;
    const auto sample=probe.observe_pong(pong,1250);
    expect(sample&&sample->elapsed_us==250&&!probe.pending(),"one untrusted RTT sample");
    expect(!probe.observe_pong(pong,1300),"duplicate pong");
    expect(probe.record_sent({0x1235,0},2000)&&
        !probe.observe_pong(pong,2100)&&probe.pending(),"old echo ignored");
    expect(!probe.observe_pong(pong,2000+RttEstimator::max_sample_us+1)&&
        !probe.pending(),"probe expiration");
    expect(probe.record_sent({0xffff,0},40000000)&&probe.record_sent({0,1},40001000),
        "new generation replaces old probe");
    const auto zero=encode_ack(0);
    pong.payload=zero;
    const auto wrapped=probe.observe_pong(pong,40002000);
    expect(wrapped&&wrapped->elapsed_us==1000,"rollover echo");
    const auto receipt=probe.receipt();
    expect(receipt.sent==4&&receipt.matched==2&&receipt.superseded==1&&
        receipt.expired==1&&!receipt.pending&&receipt.min_us==250&&receipt.max_us==1000,
        "untrusted probe accounting separates matched, superseded, expired");
    expect(probe.record_sent({1,1},40003000)&&probe.receipt().pending&&
        probe.receipt().sent==5,"pending is not counted as missing");
    probe.reset();
    const auto cleared=probe.receipt();
    expect(!cleared.pending&&cleared.sent==0&&cleared.matched==0&&
        cleared.superseded==0&&cleared.expired==0&&!cleared.min_us&&!cleared.max_us,
        "no statistics inherited across a fresh session");
    expect(!probe.pending()&&probe.record_sent({0,0},0),"new session reset");
}

void reconnect_schedule(){
    using P=ReconnectPhase;using R=ReconnectReason;
    struct Seen {R reason=R::none;std::uint32_t index=0;unsigned calls=0;bool exhausted=false;};
    Seen seen;
    const auto delay=[](void* context,R reason,std::uint32_t index) noexcept
        ->std::optional<std::uint64_t>{
        auto& s=*static_cast<Seen*>(context);s.reason=reason;s.index=index;++s.calls;
        if(s.exhausted)return std::nullopt;
        return index==0?0u:100u;
    };
    ReconnectSchedule schedule;
    expect(!schedule.start(0,0)&&schedule.start(1,10)&&!schedule.start(2,10),"initial attempt");
    expect(schedule.connected(1,20)&&schedule.failed(1,R::server_shutdown,30,delay,&seen)&&
        seen.index==0&&seen.reason==R::server_shutdown&&schedule.deadline()==31,
        "shutdown and minimum delay");
    expect(!schedule.claim(2,30)&&!schedule.failed(1,R::error,30,delay,&seen)&&
        schedule.claim(2,31)&&!schedule.claim(3,31),"single due claim");
    expect(!schedule.connected(1,31)&&!schedule.failed(1,R::timeout,31,delay,&seen)&&
        schedule.failed(2,R::timeout,32,delay,&seen)&&seen.reason==R::server_shutdown&&
        seen.index==1&&schedule.deadline()==132,"shutdown preserved on timeout");
    expect(schedule.claim(3,132)&&schedule.failed(3,R::kick,133,delay,&seen)&&
        seen.reason==R::kick&&seen.index==0,"reason change resets index");
    expect(schedule.claim(4,134)&&schedule.connected(4,140)&&
        schedule.failed(4,R::kick,141,delay,&seen)&&seen.index==0,"success resets strategy");
    expect(!schedule.claim(5,140)&&schedule.stop(4)&&!schedule.deadline()&&
        !schedule.claim(5,200)&&!schedule.start(4,200),"cancel and stale epoch");
    expect(schedule.start(5,200),"new explicit start");
    seen.exhausted=true;
    expect(schedule.failed(5,R::ban,201,delay,&seen)&&schedule.phase()==P::stopped&&
        !schedule.deadline(),"disabled or exhausted strategy");
    expect(schedule.start(6,202)&&schedule.failed(6,R::none,203,delay,&seen)&&
        schedule.phase()==P::stopped,"no retry for none");
    seen.exhausted=false;
    const auto huge=[](void*,R,std::uint32_t) noexcept ->std::optional<std::uint64_t>{
        return std::numeric_limits<std::uint64_t>::max();
    };
    expect(schedule.start(7,204)&&schedule.failed(7,R::error,205,huge,nullptr)&&
        schedule.phase()==P::stopped&&!schedule.deadline(),"overflow fails closed");
}


void reconnect_config(){
    using R=ReconnectReason;
    expect(parse_reconnect_delay("1d2h3m4s5ms")==93784005&&
        parse_reconnect_delay("0ms")==0&&parse_reconnect_delay("30d")==reconnect_delay_limit_ms,
        "duration units and bound");
    for(const auto invalid:{"","31d","1s1m","1m2m","1.5s","-1s","1","1 s","18446744073709551616ms"})
        expect(!parse_reconnect_delay(invalid),"strict duration rejection");
    ReconnectConfig config;
    expect(config.delay(R::timeout,0)==1000&&config.delay(R::timeout,6)==300000&&
        config.delay(R::timeout,99)==300000&&config.delay(R::server_shutdown,99)==300000&&
        config.delay(R::error,0)==30000&&!config.delay(R::ban,0)&&!config.delay(R::kick,0),
        "actual managed defaults and final repeat");
    const std::array<std::string_view,2> custom{"5ms","2s"},bad{"1s","bad"};
    const std::array<std::string_view,1> repeat{"repeat"};
    expect(config.set(R::timeout,custom)&&config.delay(R::timeout,100)==2000&&
        !config.set(R::timeout,bad)&&!config.set(R::timeout,repeat)&&
        config.delay(R::timeout,0)==5,"atomic config update");
    ReconnectSchedule schedule;
    expect(schedule.start(1,10)&&schedule.failed(1,R::timeout,10,ReconnectConfig::lookup,&config)&&
        schedule.deadline()==15&&schedule.claim(2,15)&&
        schedule.failed(2,R::timeout,15,ReconnectConfig::lookup,&config)&&schedule.deadline()==2015,
        "configuration drives schedule");
    expect(config.set(R::timeout,{})&&!config.delay(R::timeout,0),"empty disables retry");
}

void keepalive(){
    ConnectionClock c;using A=ConnectionClock::Action;
    expect(c.poll(0,false).action==A::invalid_time&&c.reset(100),"initialize");
    expect(c.poll(1099,true).deadline_ms==1100,"ping deadline");
    expect(c.poll(1100,false).deadline_ms==30100,"no ping precrypto");
    expect(c.poll(1100,true).action==A::ping&&c.poll(1101,true).action==A::ping,"blocked ping");
    expect(c.ping_sent(1101)&&c.poll(1101,true).deadline_ms==2101,"accepted ping");
    expect(c.authenticated_input(2000),"authenticated activity");
    expect(c.poll(10000,true).action==A::ping&&c.ping_sent(10000),"suspension");
    expect(c.poll(10000,true).deadline_ms==11000,"no burst");
    expect(c.poll(9999,true).action==A::invalid_time,"clock regression");
    expect(c.poll(32000,true).action==A::timeout&&!c.ping_sent(32000),"idle timeout");
    expect(!c.authenticated_input(32001)&&c.poll(32002,true).deadline_ms==32000&&
        c.poll(32002,true).action==A::timeout,"late packet cannot revive timed-out attempt");
    expect(c.reset(40000)&&c.authenticated_input(69999)&&
        c.poll(69999,true).action==A::ping,"new session and just-in-time input");
    expect(!c.authenticated_input(99999)&&c.poll(100000,true).action==A::timeout,
        "exact deadline fails even when receive precedes timer poll");
    expect(c.reset(110000)&&!c.ping_sent(140000)&&!c.authenticated_input(140001)&&
        c.poll(140001,false).action==A::timeout,"send path also latches expiry");
}
}
int main(){try{estimator();ping_probe();keepalive();reconnect_schedule();reconnect_config();std::cout<<"mssv RTT tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
