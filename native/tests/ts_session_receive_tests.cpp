// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_receive.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
struct Admission {
    bool allow=false;
    unsigned calls=0;
    std::array<std::uint8_t,2> received{};
    static bool invoke(void* context,const OpenedPacket& packet,
        std::span<const std::uint8_t> payload) noexcept
    {
        auto& self=*static_cast<Admission*>(context);
        ++self.calls;
        if(!self.allow||packet.size!=self.received.size())return false;
        std::copy(payload.begin(),payload.end(),self.received.begin());return true;
    }
};
void exercise()
{
    using S=ReceiveStatus;
    constexpr auto direction=Direction::server_to_client;
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    CryptoMaterial sender;SessionReceiver receiver;
    expect(sender.initialize(alpha,beta,shared)&&receiver.initialize(direction,alpha,beta,shared),"initialize");
    expect(!receiver.initialize(direction,alpha,beta,shared),"active reinitialization rejected");
    std::array<std::uint8_t,32> raw{},scratch{};
    const std::array<std::uint8_t,2> payload{1,2};
    Admission gate;
    const auto build=[&](Type type,Sequence seq){
        const auto n=seal_encrypted_packet(sender,direction,
            Header{seq.id,0,type,0},seq,payload,raw);
        expect(n.has_value(),"seal fixture");
        return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto receive=[&](std::uint32_t generation,std::span<const std::uint8_t> wire){
        scratch.fill(0x55);
        return receiver.receive(generation,wire,scratch,Admission::invoke,&gate);
    };
    auto wire=build(Type::command,{0,0});
    expect(receive(0,wire).status==S::not_admitted&&gate.calls==1&&
        !receiver.highest(Type::command)&&scratch[0]==0&&scratch[1]==0&&scratch[2]==0x55,
        "queue backpressure does not commit; plaintext cleared");
    gate.allow=true;
    expect(receive(0,wire).status==S::admitted&&gate.calls==2&&gate.received==payload&&
        receiver.highest(Type::command)->id==0,"retry accepted");
    expect(receive(0,wire).status==S::authenticated_duplicate&&gate.calls==2&&scratch[0]==0,
        "authenticated duplicate never redispatched");
    raw[0]^=1;
    expect(receive(0,wire).status==S::rejected&&gate.calls==2&&
        receiver.highest(Type::command)->id==0,"forged duplicate rejected");
    raw[0]^=1;
    expect(receive(1,wire).status==S::rejected&&gate.calls==2,"wrong generation");
    wire=build(Type::ack,{0,0});
    expect(receive(0,wire).status==S::admitted&&gate.calls==3&&
        receiver.highest(Type::ack)->id==0,"separate type lane");
    wire=build(Type::command,{129,0});
    expect(receive(0,wire).status==S::admitted&&gate.calls==4,"advance authenticated lane");
    wire=build(Type::command,{0,0});
    expect(receive(0,wire).status==S::authenticated_old&&gate.calls==4,"old packet not dispatched");
    const auto bootstrap=seal_bootstrap_packet(direction,Header{1,0,Type::command,0},payload,raw);
    expect(bootstrap&&receive(0,std::span{raw}.first(*bootstrap)).status==S::rejected&&gate.calls==4,
        "no bootstrap downgrade");
    const auto plain=seal_plain_packet(sender,direction,Header{1,0,Type::voice,0x80},payload,raw);
    expect(plain&&receive(0,std::span{raw}.first(*plain)).status==S::rejected&&gate.calls==4,
        "no cleartext downgrade");
    expect(!receiver.highest(Type::voice),"untrusted traffic cannot commit");
    receiver.reset();expect(!receiver.ready()&&!receiver.highest(Type::command),"reset");
    shared[0]=1;
    expect(receiver.initialize(direction,alpha,beta,shared)&&!receiver.highest(Type::command),
        "distinct new key starts empty");
}
}
int main(){try{exercise();std::cout<<"mssv session receive tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
