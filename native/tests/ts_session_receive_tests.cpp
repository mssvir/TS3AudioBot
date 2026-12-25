// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_receive.h"
#include "mssv/ts_command_receive.h"
#include "mssv/ts_client_session_gate.h"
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

void bounded_candidates()
{
    using S=ReceiveStatus;
    const auto first=bounded_receive_candidate({},127,127,127);
    expect(first&&first->id==127&&first->generation==0&&
        !bounded_receive_candidate({},128,127,127),"initial bound");
    const auto next=bounded_receive_candidate(Sequence{65535,0},0,127,127);
    const auto old=bounded_receive_candidate(Sequence{0,1},65535,127,127);
    expect(next&&next->generation==1&&next->id==0&&old&&old->generation==0&&old->id==65535,
        "both directions across rollover");
    expect(!bounded_receive_candidate(Sequence{0,0},65535,127,127)&&
        !bounded_receive_candidate(Sequence{65535,0xffffffffu},0,127,127)&&
        !bounded_receive_candidate(Sequence{0,0},32768,32768,0),"underflow overflow ambiguous bound");
    constexpr auto direction=Direction::server_to_client;
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    CryptoMaterial sender;SessionReceiver receiver;
    expect(sender.initialize(alpha,beta,shared)&&receiver.initialize(direction,alpha,beta,shared),"bounded init");
    std::array<std::uint8_t,32> raw{},scratch{};
    const std::array<std::uint8_t,2> payload{1,2};
    Admission gate;gate.allow=true;
    const auto build=[&](Sequence seq){
        const auto n=seal_encrypted_packet(sender,direction,
            Header{seq.id,0,Type::command,0},seq,payload,raw);
        expect(n.has_value(),"bounded fixture seal");return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto bounded=[&](std::span<const std::uint8_t> wire){
        return receiver.receive_bounded(wire,scratch,127,127,Admission::invoke,&gate);
    };
    expect(bounded(build({128,0})).status==S::rejected&&gate.calls==0&&!receiver.highest(Type::command),
        "far initial packet rejected");
    expect(bounded(build({0,0})).status==S::admitted,"bounded first");
    auto wire=build({1,0});raw[0]^=1;
    expect(bounded(wire).status==S::rejected&&receiver.highest(Type::command)->id==0,"forged candidate");
    raw[0]^=1;gate.allow=false;
    expect(bounded(wire).status==S::not_admitted&&receiver.highest(Type::command)->id==0,"no state on backpressure");
    gate.allow=true;
    expect(bounded(wire).status==S::admitted&&bounded(wire).status==S::authenticated_duplicate,"retry and duplicate");
    // Explicit low-level seed to reach rollover without 65534 EAX calls.
    wire=build({65535,0});
    expect(receiver.receive(0,wire,scratch,Admission::invoke,&gate).status==S::admitted,"seed rollover");
    expect(bounded(build({0,1})).status==S::admitted&&receiver.highest(Type::command)->generation==1,
        "new generation admitted");
    expect(bounded(build({65535,0})).status==S::authenticated_duplicate,"previous generation duplicate");
    expect(bounded(build({128,1})).status==S::rejected,"far forward rejected");
}

void command_receive_pipeline()
{
    using O=CommandReceiveOutput;
    using S=ReceiveStatus;
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    CryptoMaterial sender;CommandReceiver receiver;
    expect(sender.initialize(alpha,beta,shared)&&receiver.initialize(alpha,beta,shared),"command receiver init");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const auto packet=[&](Type type,std::uint16_t id,std::uint8_t flags,std::span<const std::uint8_t> payload){
        const auto n=seal_encrypted_packet(sender,Direction::server_to_client,
            Header{id,0,type,flags},Sequence{id,0},payload,raw);
        expect(n.has_value(),"pipeline fixture seal");return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto fragment=static_cast<std::uint8_t>(Flag::fragmented);
    const std::array<std::uint8_t,2> first{'a','='},last{'1','2'};
    auto wire=packet(Type::command,1,fragment,last);
    auto result=receiver.receive(wire,scratch);
    expect(result.status==S::admitted&&result.ack_type==Type::ack&&result.ack_id==1&&
        receiver.take(Type::command,assembled,text).status==O::wait,"out-of-order fragment");
    raw[0]^=1;expect(!receiver.receive(wire,scratch).ack_type,"forged duplicate no ACK");
    raw[0]^=1;expect(receiver.receive(wire,scratch).status==S::authenticated_duplicate,"auth duplicate");
    wire=packet(Type::command,0,fragment,first);
    expect(receiver.receive(wire,scratch).ack_id==0&&
        receiver.take(Type::command,assembled,std::span{text}.first(1)).status==O::invalid,
        "short caller storage does not consume");
    const auto message=receiver.take(Type::command,assembled,text);
    expect(message.status==O::ready&&message.size==4&&text[0]=='a'&&text[3]=='2',"ordered plaintext");
    const std::array<std::uint8_t,6> compressed{0x44,6,3,'b','=','2'};
    wire=packet(Type::command_low,0,static_cast<std::uint8_t>(Flag::compressed),compressed);
    expect(receiver.receive(wire,scratch).ack_type==Type::ack_low,"independent low lane");
    const auto decoded=receiver.take(Type::command_low,assembled,text);
    expect(decoded.status==O::ready&&decoded.size==3&&text[0]=='b'&&text[2]=='2',"QuickLZ decode");
    const std::array<std::uint8_t,1> invalid{0};
    wire=packet(Type::command,2,static_cast<std::uint8_t>(Flag::compressed),invalid);
    expect(receiver.receive(wire,scratch).status==S::admitted&&
        receiver.take(Type::command,assembled,text).status==O::failed&&!receiver.ready(),
        "malformed compression latches failure");
    expect(!receiver.initialize(alpha,beta,shared),"no implicit reset");
    receiver.reset();expect(!receiver.ready(),"teardown");
}

void client_session_confirmation()
{
    using O=SessionGateOutput;using P=ClientPhase;using S=ReceiveStatus;
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{},wrong{};
    wrong[0]=1;
    CryptoMaterial server,impostor;ClientSessionGate gate;
    expect(server.initialize(alpha,beta,shared)&&impostor.initialize(alpha,beta,wrong),"gate keys");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const auto packet=[&](const CryptoMaterial& key,std::uint16_t id,std::string_view command){
        const auto bytes=std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(command.data()),command.size());
        const auto n=seal_encrypted_packet(key,Direction::server_to_client,
            Header{id,0,Type::command,0},Sequence{id,0},bytes,raw);
        expect(n.has_value(),"gate fixture seal");return std::span<const std::uint8_t>(raw).first(*n);
    };
    expect(gate.begin(ClientHandshakeMode::modern,1,100)==1&&
        gate.prepare_trusted(1,2,alpha,beta,shared)&&!gate.clientinit_committed(1,3),"modern sequence");
    auto wire=packet(server,0,"channellistfinished");
    expect(gate.receive(1,4,wire,scratch).status==S::rejected&&!gate.application_ready(),"pre-clientinit blocked");
    expect(gate.clientek_committed(1,5)&&gate.clientinit_committed(1,6),"clientinit committed");
    expect(gate.receive(1,7,wire,scratch).status==S::admitted&&
        gate.take(1,7,Type::command,assembled,text).status==O::pre_confirmation&&!gate.application_ready(),
        "bootstrap message not application");
    wire=packet(impostor,1,"initserver aclid=42");
    expect(gate.receive(1,8,wire,scratch).status==S::rejected&&
        gate.take(1,8,Type::command,assembled,text).status==O::wait,"wrong key cannot confirm");
    wire=packet(server,1,"initserver aclid=42");
    expect(gate.receive(1,9,wire,scratch).status==S::admitted&&
        gate.take(1,9,Type::command,assembled,text).status==O::confirmed&&gate.application_ready()&&
        gate.client_id()==42,"valid EAX initserver confirms pending key");
    expect(gate.receive(1,10,wire,scratch).status==S::authenticated_duplicate&&
        gate.take(1,10,Type::command,assembled,text).status==O::wait,"no duplicate dispatch");
    wire=packet(server,2,"notifytextmessage msg=hi");
    expect(gate.receive(1,101,wire,scratch).status==S::admitted&&
        gate.take(1,101,Type::command,assembled,text).status==O::application,"normal app after confirmation");
    expect(gate.close(1)&&gate.begin(ClientHandshakeMode::legacy,102,110)==2&&
        !gate.check_time(1,103)&&!gate.check_time(2,110)&&gate.phase()==P::disconnected,
        "stale epoch and terminal handshake deadline");
}
void authenticated_voice_metadata(){
    constexpr auto direction=Direction::server_to_client;
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};shared[0]=42;
    CryptoMaterial sender;CommandReceiver receiver;
    expect(sender.initialize(alpha,beta,shared)&&receiver.initialize(alpha,beta,shared),"voice init");
    struct Observe {
        unsigned calls=0;
        Sequence outer{};
        std::uint16_t inner=0,sender=0;
        bool whisper=false,allow=false,delivered=false;
        static void consume(void* p,Sequence seq,const IncomingVoiceView& v,std::span<const std::uint8_t> payload)noexcept{
            auto& o=*static_cast<Observe*>(p);++o.calls;o.outer=seq;
            o.inner=v.voice_id;o.sender=v.sender_id;o.whisper=v.whisper;
            o.delivered=o.allow&&payload.size()==6;
        }
    } observer;
    IncomingVoiceSink sink{};sink.context=&observer;sink.authenticated=&Observe::consume;
    std::array<std::uint8_t,32> raw{},scratch{};
    const std::array<std::uint8_t,6> payload{0x12,0x34,0,7,5,0x42};
    const auto build=[&](Type type,Sequence seq){
        auto n=seal_encrypted_packet(sender,direction,Header{seq.id,0,type,0},seq,payload,raw);
        expect(n.has_value(),"voice seal");return std::span<const std::uint8_t>(raw).first(*n);
    };
    auto wire=build(Type::voice,{1,0});scratch.fill(0x55);
    expect(receiver.receive_voice(wire,scratch,sink)&&observer.calls==1&&
        observer.outer.id==1&&observer.outer.generation==0&&observer.inner==0x1234&&
        observer.sender==7&&!observer.whisper&&!observer.delivered,"outer sequence not inner");
    expect(std::all_of(scratch.begin(),scratch.begin()+6,[](auto x){return x==0;}),"voice plaintext wiped");
    observer.allow=true;
    expect(!receiver.receive_voice(wire,scratch,sink)&&observer.calls==1,"consent change cannot replay");
    wire=build(Type::voice,{2,0});raw[0]^=1;
    expect(!receiver.receive_voice(wire,scratch,sink)&&observer.calls==1,"tampered EAX never delivered");
    raw[0]^=1;
    expect(receiver.receive_voice(wire,scratch,sink)&&observer.calls==2&&observer.delivered,"authenticated voice");
    wire=build(Type::voice_whisper,{1,0});
    expect(receiver.receive_voice(wire,scratch,sink)&&observer.calls==3&&observer.whisper,"independent whisper lane");
    expect(!receiver.receive_voice(wire,scratch,sink)&&observer.calls==3,"whisper replay");
    auto plain=seal_plain_packet(sender,direction,Header{3,0,Type::voice,0x80},payload,raw);
    sink.allow_cleartext=true;
    expect(plain&&!receiver.receive_voice(std::span(raw).first(*plain),scratch,sink)&&observer.calls==3,
        "strict observer never downgrades even if legacy flag set");
}

}
int main(){try{authenticated_voice_metadata();exercise();bounded_candidates();command_receive_pipeline();client_session_confirmation();std::cout<<"mssv session receive tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
