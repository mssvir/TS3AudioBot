// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_owned_handshake_step.h"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <limits>
#include <poll.h>
#include <string_view>

namespace {
using namespace mssv::ts;
using namespace std::chrono_literals;
using Clock=InitState::Clock;

struct ObservedKey {
    PublicPoint point;
    ClientHandshakeMode mode;
};

std::optional<ObservedKey> decode_key(std::span<const std::uint8_t> wire,
    std::span<std::uint8_t> scratch) noexcept
{
    ObservedKey key{{},ClientHandshakeMode::legacy};
    LegacyHandshakeFields legacy{};
    if(decode_initial_negotiation(wire,scratch,legacy)&&
        Identity::parse_public_der(std::span{legacy.omega}.first(legacy.omega_size),key.point)) return key;
    ModernHandshakeFields modern{};
    if(!decode_initial_negotiation(wire,scratch,modern)||
        !Identity::parse_public_der(std::span{modern.omega}.first(modern.omega_size),key.point)) return std::nullopt;
    key.mode=ClientHandshakeMode::modern;
    return key;
}

std::optional<ObservedKey> local_key(std::uint16_t port,std::uint32_t seconds)
{
    using Phase=UdpOwnedPhase;
    using Step=OwnedHandshakeStep;
    using Socket=UdpSocket::State;
    Identity temporary;
    if(!temporary.generate()) return std::nullopt;
    std::array<char,1> response{};
    UdpCommandDriver<1,1> driver(response);
    sockaddr_in loopback{};
    loopback.sin_family=AF_INET;
    loopback.sin_port=htons(port);
    loopback.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(driver.open(reinterpret_cast<const sockaddr*>(&loopback),sizeof(loopback))!=0) return std::nullopt;
    const auto attempt=driver.attempt();
    const auto start=Clock::now();
    const auto deadline=start+10s;
    // Both protocol variants share Init1. This observer stops at the raw
    // negotiation datagram, before either variant can activate a session.
    if(!driver.begin_owned_init(attempt,ClientHandshakeMode::legacy,seconds,start,deadline)) return std::nullopt;

    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    for(;;){
        const auto now=Clock::now();
        if(now>=deadline) return std::nullopt;
        const auto plan=driver.owned_bootstrap_plan(attempt,now);
        if(!plan||plan->phase==Phase::expired) return std::nullopt;
        if(plan->phase==Phase::solve||plan->phase==Phase::identity_reply||plan->phase==Phase::finish_init){
            if(service_owned_handshake_work(driver,attempt,now,temporary,PublicPoint{},seconds,{},1024)!=Step::progress)
                return std::nullopt;
            continue;
        }
        if(plan->phase!=Phase::init1&&plan->phase!=Phase::negotiation) return std::nullopt;

        short events=0;
        if(plan->read_interest) events|=POLLIN;
        if(plan->write_interest) events|=POLLOUT;
        const auto remaining=std::chrono::ceil<std::chrono::milliseconds>(std::min(plan->deadline,deadline)-now);
        pollfd ready{driver.fd(),events,0};
        const int result=poll(&ready,1,static_cast<int>(std::max(remaining,0ms).count()));
        if(result<0&&errno==EINTR) continue;
        if(result<0||(ready.revents&(POLLERR|POLLNVAL|POLLHUP))) return std::nullopt;
        if(result==0) continue;
        const auto received_at=Clock::now();
        if(plan->phase==Phase::negotiation&&(ready.revents&POLLIN)){
            const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(received_at.time_since_epoch()).count();
            if(ms<0) return std::nullopt;
            const auto packet=driver.receive_owned_bootstrap(attempt,static_cast<std::uint64_t>(ms),raw);
            if(packet.state==Socket::failed||packet.state==Socket::invalid) return std::nullopt;
            if(packet.state==Socket::ok){
                if(const auto key=decode_key(std::span{raw}.first(packet.size),scratch)) return key;
            }
            continue;
        }
        const auto action=service_owned_handshake_io(driver,attempt,received_at,
            (ready.revents&POLLIN)!=0,(ready.revents&POLLOUT)!=0,raw,scratch);
        if(action==Step::failed||action==Step::invalid||action==Step::stale) return std::nullopt;
    }
}
} // namespace

int main(int argc,char** argv)
{
    if(argc!=2){std::fputs("Usage: mssv_native_local_server_key <local-UDP-port>\n",stderr);return 2;}
    const std::string_view port=argv[1];
    unsigned value=0;
    const auto parsed=std::from_chars(port.data(),port.data()+port.size(),value);
    if(parsed.ec!=std::errc{}||parsed.ptr!=port.data()+port.size()||value==0||value>65535) return 2;
    const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if(seconds<0||static_cast<std::uint64_t>(seconds)>std::numeric_limits<std::uint32_t>::max()) return 2;
    const auto key=local_key(static_cast<std::uint16_t>(value),static_cast<std::uint32_t>(seconds));
    if(!key){std::fputs("local_protocol_key_unavailable\n",stderr);return 1;}
    std::fprintf(stderr,"observed_local_protocol=%s\n",key->mode==ClientHandshakeMode::modern?"modern":"legacy");
    constexpr std::string_view hex="0123456789abcdef";
    std::array<char,PublicPoint{}.size()*2+1> output{};
    for(std::size_t i=0;i<key->point.size();++i){
        const auto byte=key->point[i];
        output[i*2]=hex[byte>>4];
        output[i*2+1]=hex[byte&15];
    }
    output.back()='\n';
    return std::fwrite(output.data(),1,output.size(),stdout)==output.size()&&std::fflush(stdout)==0?0:1;
}
