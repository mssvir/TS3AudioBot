#include "mssv/ts_rtt.h"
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
    probe.reset();
    expect(!probe.pending()&&probe.record_sent({0,0},0),"new session reset");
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
}
}
int main(){try{estimator();ping_probe();keepalive();std::cout<<"mssv RTT tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
