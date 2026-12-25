// Licensed under OSL-3.0. Native translation of VoiceReceiveAdmissionTests.
#include "mssv/native_voice_receive_owner.h"
#include <cassert>
#include <limits>
using namespace mssv::ts;
using R=VoiceReceiveAdmission::Result;
using P=VoicePacketProtection;
VoicePeer peer(){VoicePeer p;p.address[0]=127;p.address[3]=1;p.port=12345;return p;}
std::array<std::uint8_t,6> packet(std::uint16_t sender=1,std::uint8_t codec=4){
    return {0,0,static_cast<std::uint8_t>(sender>>8),static_cast<std::uint8_t>(sender),codec,0};
}
void endpoint_epoch(){
    VoiceReceiveAdmission a(50,2);auto endpoint=peer();
    assert(!a.begin(0,endpoint,0)&&a.begin(1,endpoint,10)&&a.add_sender(1,1,10));
    ++endpoint.port;
    assert(a.admit(1,endpoint,P::authenticated,false,{1,0},packet(),11)==R::endpoint);
    assert(a.admit(1,peer(),P::cleartext,false,{1,0},packet(),11)==R::unauthenticated);
    assert(a.admit(1,peer(),P::authenticated,false,{1,0},packet(),11)==R::accepted);
    assert(!a.close(2)&&a.close(1));
    assert(a.admit(1,peer(),P::authenticated,false,{2,0},packet(),12)==R::stale);
    assert(!a.begin(1,peer(),0)&&a.begin(2,peer(),0));
    assert(a.admit(2,peer(),P::authenticated,false,{1,0},packet(),0)==R::unknown_sender);
}
void lanes(){
    VoiceReceiveAdmission a(50,10);assert(a.begin(1,peer(),0)&&a.add_sender(1,1,0));
    assert(a.admit(1,peer(),P::authenticated,false,{65535,0},packet(),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,false,{0,0},packet(),0)==R::replay);
    assert(a.admit(1,peer(),P::authenticated,false,{0,1},packet(),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,false,{0,1},packet(),0)==R::replay);
    assert(a.admit(1,peer(),P::authenticated,true,{0,0},packet(),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,true,{0,0},packet(),0)==R::replay);
}
void capacity(){
    VoiceReceiveAdmission a(50,2);assert(a.begin(1,peer(),0));
    for(std::uint16_t id=1;id<=8;++id)assert(a.add_sender(1,id,0));
    assert(!a.add_sender(1,9,0));
    assert(a.admit(1,peer(),P::authenticated,false,{1,0},packet(9),0)==R::unknown_sender);
    assert(!a.remove_sender(2,1)&&a.remove_sender(1,1)&&a.add_sender(1,9,0));
    assert(a.admit(1,peer(),P::authenticated,false,{1,0},packet(9),0)==R::replay);
    assert(a.admit(1,peer(),P::authenticated,false,{2,0},packet(9),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,false,{3,0},packet(1),0)==R::unknown_sender);
}
void rate(){
    VoiceReceiveAdmission a(50,2);assert(a.begin(1,peer(),100)&&a.add_sender(1,1,100));
    auto push=[&](bool whisper,std::uint16_t seq,std::uint64_t time){
        return a.admit(1,peer(),P::authenticated,whisper,{seq,0},packet(),time);
    };
    assert(push(false,1,100)==R::accepted&&push(true,1,100)==R::accepted);
    assert(a.add_sender(1,1,100)&&push(false,2,119)==R::rate_limited);
    assert(push(false,2,120)==R::replay&&push(false,3,120)==R::accepted);
    assert(push(false,4,119)==R::invalid);
    constexpr auto max=std::numeric_limits<std::uint64_t>::max();
    assert(push(false,4,max)==R::accepted&&push(false,5,max)==R::accepted&&push(false,6,max)==R::rate_limited);
}
void legacy(){
    VoiceReceiveAdmission a(50,2,true);assert(a.begin(1,peer(),0)&&a.add_sender(1,1,0));
    const std::array<std::uint8_t,5> short_packet{};
    const std::array<std::uint8_t,4086> long_packet{};
    assert(a.admit(1,peer(),P::cleartext,false,{1,0},short_packet,0)==R::invalid);
    assert(a.admit(1,peer(),P::cleartext,false,{2,0},long_packet,0)==R::invalid);
    assert(a.admit(1,peer(),P::cleartext,false,{3,0},packet(1,127),0)==R::unsupported);
    assert(a.admit(1,peer(),P::cleartext,false,{4,0},packet(0),0)==R::invalid);
    assert(a.admit(1,peer(),P::cleartext,false,{5,0},packet(),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,false,{5,0},packet(),0)==R::accepted);
    assert(a.admit(1,peer(),P::authenticated,false,{5,0},packet(),0)==R::replay);
    assert(a.admit(1,peer(),P::cleartext,false,{5,0},packet(),0)==R::replay);
}
int main(){endpoint_epoch();lanes();capacity();rate();legacy();}
