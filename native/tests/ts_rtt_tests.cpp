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
int main(){try{estimator();keepalive();std::cout<<"mssv RTT tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
