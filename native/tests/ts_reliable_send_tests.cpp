// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_reliable_send.h"
#include "mssv/ts_ack_queue.h"
#include "mssv/ts_ack_receive.h"
#include "mssv/ts_client_command_session.h"
#include "mssv/ts_tracked_send.h"
#include "mssv/ts_session_receive.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
struct MockWire {
    WireSend result=WireSend::accepted;
    std::array<std::uint8_t,normal_outgoing_limit> last{};
    std::size_t length=0,calls=0;
    static WireSend send(void* context,std::span<const std::uint8_t> bytes) noexcept
    {
        auto& self=*static_cast<MockWire*>(context);++self.calls;
        if(bytes.size()>self.last.size())return WireSend::fatal;
        self.length=bytes.size();std::copy(bytes.begin(),bytes.end(),self.last.begin());
        return self.result;
    }
};
using Sender=ReliableCommandSender<1>;
struct AckGate {
    Sender* sender;
    std::uint64_t now;
    bool matched=false;
    static bool admit(void* context,const OpenedPacket& packet,std::span<const std::uint8_t> payload) noexcept
    {
        auto& self=*static_cast<AckGate*>(context);
        self.matched=self.sender->acknowledge_authenticated(packet,payload,self.now);
        return self.matched;
    }
};
void staged_voice_boundary()
{
    using P=ReliablePoll;
    Sender sender;CryptoMaterial peer;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const std::array<std::uint8_t,2> old_audio{0xaa,0xbb},new_audio{0xcc,0xdd};
    const std::array<std::uint16_t,1> clients{42};
    const auto dir=Direction::client_to_server;
    expect(sender.initialize(dir,SendStart::modern_client,alpha,beta,shared)&&
        peer.initialize(alpha,beta,shared),"boundary initialize");
    MockWire transport;transport.result=WireSend::would_block;
    expect(sender.stage_voice(7,VoiceCodec::opus_music,old_audio,0)&&
        sender.poll(1,MockWire::send,&transport)==P::blocked,"old voice blocked");
    const auto calls=transport.calls;
    expect(sender.discard_staged_voice(2)&&!sender.has_pending()&&
        sender.poll(2,MockWire::send,&transport)==P::idle&&transport.calls==calls,
        "discard never sends or retries old voice");
    transport.result=WireSend::accepted;
    expect(sender.stage_voice(7,VoiceCodec::opus_music,new_audio,3)&&
        sender.poll(3,MockWire::send,&transport)==P::sent,"new voice sent");
    const auto next=open_plain_packet(peer,dir,std::span{transport.last}.first(transport.length));
    expect(next&&next->header.packet_id==1&&next->payload.size()==5&&
        next->payload[3]==0xcc&&next->payload[4]==0xdd,"sequence not reused; only new audio");
    expect(sender.stage_whisper(7,VoiceCodec::opus_voice,{},clients,old_audio,4)&&
        sender.discard_staged_voice(4)&&!sender.has_pending(),"discard whisper");
    expect(sender.stage_group_whisper(7,VoiceCodec::opus_music,WhisperGroupType::all_clients,
        WhisperGroupTarget::all_channels,0,old_audio,5)&&sender.discard_staged_voice(5)&&
        !sender.has_pending(),"discard group whisper");
    expect(sender.stage(0x20,7,new_audio,6)&&sender.discard_staged_voice(6)&&sender.has_pending()&&
        sender.poll(6,MockWire::send,&transport)==P::sent&&sender.outstanding()==1,
        "preserve staged reliable command");
    expect(sender.stage_receive_ack(Type::ack,7,9,7)&&sender.discard_staged_voice(7)&&
        sender.has_pending()&&sender.poll(7,MockWire::send,&transport)==P::sent&&
        sender.outstanding()==1,"preserve ACK and retransmit queue");
}
void exercise()
{
    using P=ReliablePoll;
    Sender sender;SessionReceiver receiver;CryptoMaterial server;
    const std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    const auto outbound=Direction::client_to_server;
    const auto inbound=Direction::server_to_client;
    expect(sender.initialize(outbound,SendStart::modern_client,alpha,beta,shared)&&
        receiver.initialize(inbound,alpha,beta,shared)&&server.initialize(alpha,beta,shared),"initialize");
    const std::array<std::uint8_t,2> cmd{1,2};
    MockWire transport;
    expect(sender.stage(0x20,7,cmd,0)&&!sender.stage(0x20,7,cmd,0),"reserve pending");
    transport.result=WireSend::would_block;
    expect(sender.poll(10,MockWire::send,&transport)==P::blocked&&sender.outstanding()==0,"blocked initial");
    const auto original=transport.last;const auto original_length=transport.length;
    expect(sender.poll(999,MockWire::send,&transport)==P::blocked&&transport.last==original,
        "blocked wire unchanged");
    transport.result=WireSend::accepted;
    expect(sender.poll(1000,MockWire::send,&transport)==P::sent&&sender.outstanding()==1&&
        transport.length==original_length&&transport.last==original,"first accepted");
    expect(!sender.stage(0x20,7,cmd,1000),"full queue before sequence allocation");
    expect(sender.poll(1999,MockWire::send,&transport)==P::wait,"timer begins on accepted send");
    transport.result=WireSend::would_block;
    expect(sender.poll(2000,MockWire::send,&transport)==P::blocked&&transport.last==original,"blocked retry");
    transport.result=WireSend::accepted;
    expect(sender.poll(2001,MockWire::send,&transport)==P::sent&&transport.last==original,"exact retry");
    std::array<std::uint8_t,32> raw{},scratch{};
    const auto ack=encode_ack(2);
    const auto n=seal_encrypted_packet(server,inbound,Header{0,0,Type::ack,0},{0,0},ack,raw);
    expect(n.has_value(),"synthetic server ACK");
    AckGate gate{&sender,2002};
    raw[0]^=1;
    expect(receiver.receive(0,std::span{raw}.first(*n),scratch,AckGate::admit,&gate).status==
        ReceiveStatus::rejected&&sender.outstanding()==1&&!gate.matched,"forged ACK cannot release");
    raw[0]^=1;
    expect(receiver.receive(0,std::span{raw}.first(*n),scratch,AckGate::admit,&gate).status==
        ReceiveStatus::admitted&&sender.outstanding()==0&&gate.matched,"authenticated ACK releases");
    expect(receiver.receive(0,std::span{raw}.first(*n),scratch,AckGate::admit,&gate).status==
        ReceiveStatus::authenticated_duplicate,"duplicate ACK not dispatched");
    expect(sender.stage(0x20,7,cmd,2003)&&sender.poll(2003,MockWire::send,&transport)==P::sent,
        "next command");
    const auto view=parse_datagram(outbound,std::span{transport.last}.first(transport.length));
    expect(view&&view->header.packet_id==3,"backpressure did not burn ID");
    expect(sender.poll(32003,MockWire::send,&transport)==P::failed&&!sender.ready(),"retry lifetime");
    shared[0]=1;
    expect(sender.initialize(outbound,SendStart::legacy_client,alpha,beta,shared)&&
        sender.stage(0,0,cmd,0),"new session");
    transport.result=WireSend::would_block;
    expect(sender.poll(30000,MockWire::send,&transport)==P::failed&&!sender.ready(),
        "unsent lifetime bounded");
    shared[0]=2;
    expect(sender.initialize(outbound,SendStart::legacy_client,alpha,beta,shared)&&
        sender.stage(0,0,cmd,10),"new session again");
    expect(sender.poll(9,MockWire::send,&transport)==P::failed&&!sender.ready(),"clock rollback");
}

void tracked_send_integration()
{
    using T=TrackedSendStatus;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    ClientSessionGate gate;Sender sender;CryptoMaterial server;
    std::array<char,64> body{},command{};
    CommandResponse response(body);
    expect(stage_confirmed_request(gate,1,sender,response,"whoami",{},1,0,100,command).status==
        T::not_ready,"no request before confirmation");
    expect(gate.begin(ClientHandshakeMode::legacy,0,100)==1&&gate.prepare_trusted(1,1,alpha,beta,shared)&&
        sender.initialize(Direction::client_to_server,SendStart::legacy_client,alpha,beta,shared)&&
        server.initialize(alpha,beta,shared),"shared session setup");
    const std::array<std::uint8_t,10> init{'c','l','i','e','n','t','i','n','i','t'};
    MockWire transport;
    expect(sender.stage(0x20,0,init,2)&&sender.poll(2,MockWire::send,&transport)==ReliablePoll::sent&&
        gate.clientinit_committed(1,2),"existing sender consumes init ID");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const std::string_view confirmation="initserver aclid=7";
    const auto confirm=seal_encrypted_packet(server,Direction::server_to_client,
        Header{0,0,Type::command,0},Sequence{0,0},
        {reinterpret_cast<const std::uint8_t*>(confirmation.data()),confirmation.size()},raw);
    expect(confirm&&gate.receive(1,3,std::span{raw}.first(*confirm),scratch).status==ReceiveStatus::admitted&&
        gate.take(1,3,Type::command,assembled,text).status==SessionGateOutput::confirmed,"confirm");
    expect(stage_confirmed_request(gate,1,sender,response,"whoami",{},2,4,100,command).status==T::busy&&
        response.phase()==ResponsePhase::idle,"full reliable queue cancels unsent request");
    const auto ack=encode_ack(1);
    // Synthetic authenticated admission metadata, no claim of live ACK.
    expect(sender.acknowledge_authenticated(OpenedPacket{Header{0,0,Type::ack,0},0,2},ack,5),"release init");
    expect(stage_confirmed_request(gate,2,sender,response,"whoami",{},3,5,100,command).status==T::not_ready,
        "stale epoch");
    const auto staged=stage_confirmed_request(gate,1,sender,response,"whoami",{},4,6,100,command);
    expect(staged.status==T::staged&&staged.request&&staged.request->code==2&&
        response.phase()==ResponsePhase::waiting&&
        stage_confirmed_request(gate,1,sender,response,"whoami",{},5,6,100,command).status==T::busy,
        "exclusive admitted request");
    expect(sender.poll(6,MockWire::send,&transport)==ReliablePoll::sent,"send request");
    const auto opened=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{transport.last}.first(transport.length),scratch);
    expect(opened&&opened->header.packet_id==2&&opened->header.client_id==7&&
        std::string_view(reinterpret_cast<const char*>(scratch.data()),opened->size)=="whoami return_code=2",
        "reuse existing sequence and canonical return code");
    expect(response.receive("clid=7",7).kind==ResponseInput::body&&
        response.receive("error id=0 msg=ok return_code=2",8).kind==ResponseInput::completed,
        "correlate synthetic ordered response");
}

void outgoing_receive_ack()
{
    using P=ReliablePoll;
    Sender sender;CryptoMaterial server;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const auto direction=Direction::client_to_server;
    expect(sender.initialize(direction,SendStart::legacy_client,alpha,beta,shared)&&
        server.initialize(alpha,beta,shared),"ACK session");
    MockWire transport;
    const std::array<std::uint8_t,2> cmd{1,2};
    expect(sender.stage(0x20,7,cmd,0)&&
        !sender.stage_receive_ack(Type::ack,7,8,0)&&
        sender.poll(0,MockWire::send,&transport)==P::sent&&sender.outstanding()==1,"pending and full queue");
    expect(!sender.stage_receive_ack(Type::command,7,8,1)&&
        sender.stage_receive_ack(Type::ack,7,8,1),"ACK independent of command capacity");
    transport.result=WireSend::would_block;
    expect(sender.poll(1,MockWire::send,&transport)==P::blocked,"blocked ACK");
    const auto original=transport.last;
    transport.result=WireSend::accepted;
    expect(sender.poll(2,MockWire::send,&transport)==P::sent&&transport.last==original&&
        sender.outstanding()==1,"immutable ACK retry, no queue insertion");
    std::array<std::uint8_t,32> scratch{};
    auto opened=open_encrypted_packet(server,direction,0,
        std::span{transport.last}.first(transport.length),scratch);
    expect(opened&&opened->header.type==Type::ack&&opened->header.packet_id==0&&
        opened->header.client_id==7&&opened->size==2&&read_be16(scratch.data())==8,"encrypted ACK wire");
    expect(sender.stage_receive_ack(Type::ack_low,7,9,3)&&
        sender.poll(3,MockWire::send,&transport)==P::sent&&sender.outstanding()==1,"low ACK");
    const auto plain=open_plain_packet(server,direction,std::span{transport.last}.first(transport.length));
    expect(plain&&plain->header.type==Type::ack_low&&plain->header.packet_id==0&&
        plain->payload.size()==2&&read_be16(plain->payload.data())==9,"explicit legacy low ACK");
    expect(sender.stage_receive_ack(Type::ack,7,10,4)&&sender.poll(4,MockWire::send,&transport)==P::sent,
        "next ACK");
    opened=open_encrypted_packet(server,direction,0,std::span{transport.last}.first(transport.length),scratch);
    expect(opened&&opened->header.packet_id==1&&read_be16(scratch.data())==10,"separate ACK counter");
    expect(sender.poll(999,MockWire::send,&transport)==P::wait&&
        sender.poll(1000,MockWire::send,&transport)==P::sent,"command timer unaffected");
    const auto command=parse_datagram(direction,std::span{transport.last}.first(transport.length));
    expect(command&&command->header.type==Type::command&&command->header.packet_id==1,"only command retried");
}

void queued_receive_ack()
{
    using E=AckEnqueue;using A=AckStage;using P=ReliablePoll;
    AckQueue<2> queue;Sender sender;CryptoMaterial server;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const auto direction=Direction::client_to_server;
    expect(queue.begin(1,10)&&sender.initialize(direction,SendStart::legacy_client,alpha,beta,shared)&&
        server.initialize(alpha,beta,shared),"ACK queue setup");
    const CommandReceiveInput first{ReceiveStatus::admitted,Type::ack,8,0};
    const CommandReceiveInput duplicate{ReceiveStatus::authenticated_duplicate,Type::ack,8,0};
    const CommandReceiveInput second{ReceiveStatus::admitted,Type::ack_low,8,0};
    expect(queue.enqueue(2,first,10)==E::stale_epoch&&queue.enqueue(1,{},10)==E::ignored&&
        queue.enqueue(1,first,10)==E::queued&&queue.enqueue(1,duplicate,11)==E::duplicate&&
        queue.deadline()==30010&&queue.enqueue(1,second,12)==E::queued&&queue.size()==2,
        "queue coalesces only same lane and generation");
    const std::array<std::uint8_t,1> cmd{1};
    MockWire transport;
    expect(sender.stage(0x20,7,cmd,12)&&queue.stage_next(1,7,sender,12)==A::busy&&queue.size()==2&&
        sender.poll(12,MockWire::send,&transport)==P::sent,"busy leaves ACK queued");
    expect(queue.stage_next(1,7,sender,13)==A::staged&&queue.size()==1,"FIFO stage");
    transport.result=WireSend::would_block;
    expect(sender.poll(13,MockWire::send,&transport)==P::blocked&&
        queue.stage_next(1,7,sender,13)==A::busy&&queue.size()==1,"blocked sealed ACK owned by sender");
    transport.result=WireSend::accepted;
    expect(sender.poll(14,MockWire::send,&transport)==P::sent&&sender.outstanding()==1,"send normal ACK");
    std::array<std::uint8_t,32> scratch{};
    const auto normal=open_encrypted_packet(server,direction,0,std::span{transport.last}.first(transport.length),scratch);
    expect(normal&&normal->header.type==Type::ack&&read_be16(scratch.data())==8,"FIFO normal wire");
    expect(queue.stage_next(1,7,sender,15)==A::staged&&sender.poll(15,MockWire::send,&transport)==P::sent&&
        queue.size()==0&&queue.stage_next(1,7,sender,15)==A::idle,"low ACK stage and drain");
    const auto low=open_plain_packet(server,direction,std::span{transport.last}.first(transport.length));
    expect(low&&low->header.type==Type::ack_low&&read_be16(low->payload.data())==8,"FIFO low wire");
    expect(queue.enqueue(1,first,20)==E::queued&&queue.enqueue(1,second,20)==E::queued&&
        queue.enqueue(1,{ReceiveStatus::admitted,Type::ack,9,0},20)==E::failed&&queue.failed(),
        "overflow fails closed");
    expect(queue.close(1)&&!queue.begin(1,21)&&queue.begin(2,21)&&queue.enqueue(2,first,21)==E::queued&&
        queue.enqueue(2,{ReceiveStatus::admitted,Type::ack,8,1},22)==E::failed,"wrapped ID ambiguity");
    expect(queue.close(2)&&queue.begin(3,23)&&queue.enqueue(3,first,23)==E::queued&&
        queue.enqueue(3,duplicate,30023)==E::failed&&queue.failed(),"duplicate cannot extend deadline");
}

void authenticated_ack_integration()
{
    using S=ReceiveStatus;using P=ReliablePoll;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    ClientSessionGate gate;Sender sender;CryptoMaterial server;
    const auto inbound=Direction::server_to_client;
    expect(gate.begin(ClientHandshakeMode::legacy,0,100)==1&&
        gate.prepare_trusted(1,1,alpha,beta,shared)&&
        sender.initialize(Direction::client_to_server,SendStart::legacy_client,alpha,beta,shared)&&
        server.initialize(alpha,beta,shared),"ACK receive setup");
    const std::array<std::uint8_t,1> cmd{1};
    MockWire transport;
    expect(sender.stage(0x20,0,cmd,2)&&sender.poll(2,MockWire::send,&transport)==P::sent&&
        gate.clientinit_committed(1,2),"clientinit committed");
    std::array<std::uint8_t,128> raw{},scratch{};
    const auto make_ack=[&](std::uint16_t wire_id,std::uint16_t target){
        const auto payload=encode_ack(target);
        const auto n=seal_encrypted_packet(server,inbound,Header{wire_id,0,Type::ack,0},
            Sequence{wire_id,0},payload,raw);
        expect(n.has_value(),"ACK fixture");
        return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto early=make_ack(0,2);const auto early_size=early.size();
    const auto early_bytes=raw;
    auto result=receive_command_ack(gate,sender,1,3,early,scratch);
    expect(result.status==S::admitted&&!result.matched&&sender.outstanding()==1,"unknown ACK consumed");
    auto wire=make_ack(1,1);raw[0]^=1;
    expect(receive_command_ack(gate,sender,1,4,wire,scratch).status==S::rejected&&
        sender.outstanding()==1,"forged ACK no release");
    raw[0]^=1;
    expect(receive_command_ack(gate,sender,2,4,wire,scratch).status==S::rejected,"stale epoch");
    result=receive_command_ack(gate,sender,1,4,wire,scratch);
    expect(result.status==S::admitted&&result.matched&&sender.outstanding()==0,"authenticated release");
    const std::string_view confirmation="initserver aclid=7";
    const auto n=seal_encrypted_packet(server,inbound,Header{0,0,Type::command,0},Sequence{0,0},
        {reinterpret_cast<const std::uint8_t*>(confirmation.data()),confirmation.size()},raw);
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    expect(n&&gate.receive(1,5,std::span{raw}.first(*n),scratch).status==S::admitted&&
        gate.take(1,5,Type::command,assembled,text).status==SessionGateOutput::confirmed,"confirm");
    expect(sender.stage(0x20,7,cmd,6)&&sender.poll(6,MockWire::send,&transport)==P::sent,"second command");
    result=receive_command_ack(gate,sender,1,7,std::span{early_bytes}.first(early_size),scratch);
    expect(result.status==S::authenticated_duplicate&&!result.matched&&sender.outstanding()==1,
        "unknown replay cannot release future command");
    const auto low_payload=encode_ack(2);
    const auto low=seal_plain_packet(server,inbound,Header{0,0,Type::ack_low,0x80},low_payload,raw);
    expect(low&&receive_command_ack(gate,sender,1,7,std::span{raw}.first(*low),scratch).status==S::rejected&&
        sender.outstanding()==1,"no ACK-low fallback");
    result=receive_command_ack(gate,sender,1,8,make_ack(2,2),scratch);
    expect(result.status==S::admitted&&result.matched&&sender.outstanding()==0,"fresh ACK release");
}

void keepalive_session()
{
    using I=CommandSessionInput;using P=ReliablePoll;
    std::array<char,64> body{};
    ClientCommandSession<2,2> session(body,true);
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    CryptoMaterial server;
    const auto inbound=Direction::server_to_client;
    const auto outbound=Direction::client_to_server;
    expect(server.initialize(alpha,beta,shared)&&
        session.begin_trusted(ClientHandshakeMode::legacy,0,100,alpha,beta,shared,
            "clientinit client_nickname=bot")==1,"keepalive session");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    MockWire transport;
    const auto encrypted=[&](Type type,std::span<const std::uint8_t> payload){
        const auto n=seal_encrypted_packet(server,inbound,Header{0,0,type,0},Sequence{0,0},payload,raw);
        expect(n.has_value(),"encrypted control fixture");
        return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto plain=[&](Type type,std::uint16_t id,std::span<const std::uint8_t> payload){
        const auto n=seal_plain_packet(server,inbound,Header{id,0,type,0x80},payload,raw);
        expect(n.has_value(),"cleartext control fixture");
        return std::span<const std::uint8_t>(raw).first(*n);
    };
    expect(session.receive(1,0,plain(Type::ping,9,{}),scratch)==I::ignored,"preconfirmation ping ignored");
    expect(session.poll(1,1,MockWire::send,&transport)==P::sent,"init");
    const auto ack=encode_ack(1);
    expect(session.receive(1,2,encrypted(Type::ack,ack),scratch)==I::admitted,"init ACK");
    const std::string_view confirm="initserver aclid=7";
    expect(session.receive(1,3,encrypted(Type::command,
        {reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()}),scratch)==I::admitted&&
        session.take(1,3,Type::command,assembled,text).status==SessionGateOutput::confirmed&&
        session.poll(1,3,MockWire::send,&transport)==P::sent,"confirmed and ACK sent");
    const auto wait=session.schedule(1,4);
    const auto due=session.schedule(1,1003);
    expect(wait&&!wait->write_interest&&wait->deadline_ms==1003&&
        due&&due->write_interest&&due->deadline_ms==30003,"keepalive readiness");
    transport.result=WireSend::would_block;
    expect(session.poll(1,1003,MockWire::send,&transport)==P::blocked,"blocked ping");
    const auto saved=transport.last;
    const auto pong=encode_ack(0);
    expect(session.receive(1,1003,plain(Type::pong,0,pong),scratch)==I::ignored,"unsent ping not correlated");
    transport.result=WireSend::accepted;
    expect(session.poll(1,1004,MockWire::send,&transport)==P::sent&&transport.last==saved,"exact ping retry");
    const auto sent=open_plain_packet(server,outbound,std::span{transport.last}.first(transport.length));
    expect(sent&&sent->header.type==Type::ping&&sent->header.packet_id==0&&sent->payload.empty(),"ping wire");
    expect(session.receive(1,1005,plain(Type::pong,0,pong),scratch)==I::control,"pong diagnostic");
    const auto sample=session.take_ping_rtt(1);
    expect(sample&&sample->elapsed_us==1000&&!session.take_ping_rtt(1)&&
        session.receive(1,1005,plain(Type::pong,0,pong),scratch)==I::ignored,"one diagnostic only");
    auto ping=plain(Type::ping,9,{});raw[0]^=1;
    expect(session.receive(1,1006,ping,scratch)==I::ignored,"bad prefix");raw[0]^=1;
    expect(session.receive(1,1006,ping,scratch)==I::control&&
        session.receive(1,1006,ping,scratch)==I::ignored&&
        session.poll(1,1006,MockWire::send,&transport)==P::sent,"bounded pong");
    const auto response=open_plain_packet(server,outbound,std::span{transport.last}.first(transport.length));
    expect(response&&response->header.type==Type::pong&&response->payload.size()==2&&
        read_be16(response->payload.data())==9,"pong wire");
    expect(session.receive(1,1007,ping,scratch)==I::ignored,"rate limit after send");
    expect(session.receive(1,30003,plain(Type::ping,10,{}),scratch)==I::failed&&
        !session.active(),"cleartext cannot extend authenticated idle");
}

void command_session_owner()
{
    using I=CommandSessionInput;using O=SessionGateOutput;using P=ReliablePoll;
    using T=TrackedSendStatus;
    std::array<char,64> body{},command{};
    ClientCommandSession<2,2> session(body);
    const std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    CryptoMaterial server;
    const auto inbound=Direction::server_to_client;
    expect(server.initialize(alpha,beta,shared)&&
        !session.begin_trusted(ClientHandshakeMode::legacy,0,100,alpha,beta,shared,"whoami")&&
        session.begin_trusted(ClientHandshakeMode::legacy,0,100,alpha,beta,shared,
            "clientinit client_nickname=bot")==1,"single owned session");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const auto packet=[&](Type type,std::uint16_t id,std::span<const std::uint8_t> payload){
        const auto n=seal_encrypted_packet(server,inbound,Header{id,0,type,0},Sequence{id,0},payload,raw);
        expect(n.has_value(),"owner fixture seal");return std::span<const std::uint8_t>(raw).first(*n);
    };
    const auto message=[&](std::uint16_t id,std::string_view value){
        return packet(Type::command,id,{reinterpret_cast<const std::uint8_t*>(value.data()),value.size()});
    };
    MockWire transport;transport.result=WireSend::would_block;
    auto wire=message(0,"initserver aclid=7");
    expect(session.poll(1,1,MockWire::send,&transport)==P::blocked&&
        session.receive(1,1,wire,scratch)==I::ignored&&!session.ready(),"blocked init cannot activate");
    transport.result=WireSend::accepted;
    expect(session.poll(1,2,MockWire::send,&transport)==P::sent&&session.outstanding()==1,"init committed");
    const auto ack=encode_ack(1);
    expect(session.receive(1,3,packet(Type::ack,0,ack),scratch)==I::admitted&&
        session.outstanding()==0,"owned ACK release");
    wire=message(0,"initserver aclid=7");raw[0]^=1;
    expect(session.receive(1,4,wire,scratch)==I::ignored&&session.queued_acks()==0,"forged ignored");
    raw[0]^=1;
    expect(session.receive(1,4,wire,scratch)==I::admitted&&
        session.receive(1,4,wire,scratch)==I::duplicate&&session.queued_acks()==1&&
        session.take(1,4,Type::command,assembled,text).status==O::confirmed&&session.ready(),"confirm and coalesce");
    expect(session.request(1,4,"whoami",{},9,100,command).status==T::busy&&
        session.poll(1,4,MockWire::send,&transport)==P::sent&&session.queued_acks()==0,"ACK priority");
    const std::array<std::uint8_t,2> audio{0xaa,0xbb};
    expect(session.stage_voice(1,4,VoiceCodec::opus_music,audio)==VoiceStageStatus::staged&&
        !session.discard_staged_voice(2,4)&&session.discard_staged_voice(1,4)&&
        session.poll(1,4,MockWire::send,&transport)==P::idle,"epoch guarded voice barrier");
    expect(session.request(1,5,"whoami",{},9,100,command).status==T::staged&&
        session.poll(1,5,MockWire::send,&transport)==P::sent,"tracked request");
    expect(session.receive(1,6,message(1,"clid=7"),scratch)==I::admitted&&
        session.take(1,6,Type::command,assembled,text).response->kind==ResponseInput::body,"response body");
    expect(session.receive(1,7,message(2,"error id=0 msg=ok return_code=1"),scratch)==I::admitted,"terminal receive");
    const auto done=session.take(1,7,Type::command,assembled,text);
    expect(done.response&&done.response->kind==ResponseInput::completed&&done.response->request&&
        done.response->request->token==9&&done.response->body=="clid=7","owned correlation");
    expect(session.poll(1,8,MockWire::send,&transport)==P::sent&&
        session.poll(1,8,MockWire::send,&transport)==P::sent,"drain ACKs");
    const auto ack2=encode_ack(2);
    expect(session.receive(1,9,packet(Type::ack,1,ack2),scratch)==I::admitted&&
        session.request(1,10,"whoami",{},10,5,command).status==T::staged,"next request");
    expect(session.poll(1,15,MockWire::send,&transport)==P::failed&&!session.active(),"request expiry closes before send");
    shared[0]=1;
    expect(!session.begin_trusted(ClientHandshakeMode::legacy,16,100,alpha,beta,shared,
        "clientinit client_nickname=bot"),"drain abandoned before reconnect");
    const auto abandoned=session.take_abandoned();
    expect(abandoned&&abandoned->token==10&&!session.take_abandoned()&&
        session.begin_trusted(ClientHandshakeMode::legacy,16,100,alpha,beta,shared,
            "clientinit client_nickname=bot")==2,"fresh epoch");
    expect(session.receive(1,17,wire,scratch)==I::stale&&session.active()&&
        session.close(2)&&!session.active(),"stale epoch isolated");
}
void fragmented_bootstrap_handoff()
{
    using I=CommandSessionInput;using O=SessionGateOutput;using P=ReliablePoll;
    const std::array<std::uint8_t,10> alpha{};
    const std::array<std::uint8_t,54> beta{};
    const std::array<std::uint8_t,64> shared{};
    std::array<char,64> body{};
    ClientCommandSession<2,2> session(body);
    CryptoMaterial server;
    constexpr std::uint16_t count=3;
    expect(server.initialize(alpha,beta,shared)&&
        session.begin_trusted(ClientHandshakeMode::modern,0,100,alpha,beta,shared,
            "clientinit client_nickname=bot",count)==1,"fragment-count handoff");
    std::array<std::uint8_t,128> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    MockWire transport;
    expect(session.poll(1,1,MockWire::send,&transport)==P::sent,"modern clientinit committed");
    const auto init=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{transport.last}.first(transport.length),scratch);
    expect(init&&init->header.type==Type::command&&init->header.packet_id==2,
        "clientinit command lane independent of initial ACK count");
    const auto incoming=[&](std::uint16_t id){
        const std::string_view value("initserver aclid=7\0",19);
        const auto n=seal_encrypted_packet(server,Direction::server_to_client,
            Header{id,0,Type::command,0},Sequence{id,0},
            {reinterpret_cast<const std::uint8_t*>(value.data()),value.size()},raw);
        expect(n.has_value(),"fixture initserver");
        return session.receive(1,2,std::span{raw}.first(*n),scratch);
    };
    expect(incoming(count-1)==I::ignored&&!session.ready(),"consumed fragment cannot confirm");
    expect(incoming(count)==I::admitted&&
        session.take(1,2,Type::command,assembled,text).status==O::confirmed&&session.ready(),
        "encrypted initserver starts after final fragment");
    expect(session.poll(1,2,MockWire::send,&transport)==P::sent,"confirmation ACK committed");
    const auto ack=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{transport.last}.first(transport.length),scratch);
    expect(ack&&ack->header.type==Type::ack&&ack->header.packet_id==count&&
        ack->header.client_id==7&&read_be16(scratch.data())==count,"ACK count continued");
    expect(session.close(1),"session closed");
}

// Synthetic encrypted server messages: no socket or real credentials.
// Exercise the same session owner as the CLI, including full-size fields,
// compression, fragment ordering and failure reporting.
void authenticated_initserver_matrix()
{
    using I=CommandSessionInput;using O=SessionGateOutput;using P=ReliablePoll;
    const std::array<std::uint8_t,10> alpha{};
    const std::array<std::uint8_t,54> beta{};
    const std::array<std::uint8_t,64> shared{};
    std::string wide="initserver aclid=7 pv=3";
    for(unsigned i=0;i<70;++i)wide+=" x"+std::to_string(i)+"=value";
    wide.push_back('\0');
    const auto check=[&](std::string_view value,bool compress,bool split,
        SessionCommandIssue issue){
        std::array<char,64> body{};
        ClientCommandSession<2,8> session(body);
        CryptoMaterial server;
        expect(server.initialize(alpha,beta,shared)&&
            session.begin_trusted(ClientHandshakeMode::modern,0,100,alpha,beta,shared,
                "clientinit client_nickname=bot",2)==1,"matrix setup");
        MockWire transport;
        expect(session.poll(1,1,MockWire::send,&transport)==P::sent,"matrix init committed");
        std::array<std::uint8_t,normal_outgoing_limit> raw{},scratch{};
        std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{},packed{};
        std::array<std::uint8_t,command_text_limit> text{};
        std::span<const std::uint8_t> payload(reinterpret_cast<const std::uint8_t*>(value.data()),value.size());
        if(compress){
            const auto result=QuickLzEncoder::encode(payload,packed);
            expect(result.status==QuickLzEncoder::Status::ok,"matrix compression");
            payload=std::span{packed}.first(result.size);
        }
        const auto send=[&](std::uint16_t id,std::uint8_t flags,std::span<const std::uint8_t> bytes){
            const auto n=seal_encrypted_packet(server,Direction::server_to_client,
                Header{id,0,Type::command,flags},Sequence{id,0},bytes,raw);
            expect(n.has_value(),"matrix authenticated fixture");
            return session.receive(1,2,std::span{raw}.first(*n),scratch);
        };
        const auto compressed=compress?static_cast<std::uint8_t>(Flag::compressed):std::uint8_t{0};
        const auto fragment=static_cast<std::uint8_t>(Flag::fragmented);
        if(split){
            const auto half=payload.size()/2;
            expect(half>0&&half<=CommandAssembly::fragment_capacity&&
                payload.size()-half<=CommandAssembly::fragment_capacity,"fixture size");
            expect(send(3,fragment,payload.subspan(half))==I::admitted,"out of order last");
            expect(session.take(1,2,Type::command,assembled,text).status==O::wait&&
                !session.ready(),"no confirmation across hole");
            expect(send(2,static_cast<std::uint8_t>(compressed|fragment),payload.first(half))==I::admitted,
                "first fragment admitted");
        }else expect(send(2,compressed,payload)==I::admitted,"single fragment admitted");
        const auto result=session.take(1,2,Type::command,assembled,text);
        if(issue==SessionCommandIssue::none){
            expect(result.status==O::confirmed&&session.ready()&&result.size==value.size()-1,
                "authenticated initserver normalized and confirmed");
            expect(session.close(1),"matrix close");
        }else expect(result.status==O::failed&&result.issue==issue&&!session.active(),
            "malformed command rejected with bounded diagnostic");
    };
    check(wide,false,true,SessionCommandIssue::none);
    check(wide,true,true,SessionCommandIssue::none);
    check(std::string_view("initserver aclid=7\0\0",20),false,false,SessionCommandIssue::receive_decode);
    check(std::string_view("initserver aclid=\0" "7",19),false,false,SessionCommandIssue::receive_decode);
    check("initserver aclid=0",false,false,SessionCommandIssue::initserver_fields);
    check("initserver aclid=7 aclid=8",false,false,SessionCommandIssue::lexical);
}

void bootstrap_permission_catalog()
{
    using I=CommandSessionInput;using O=SessionGateOutput;using P=ReliablePoll;
    const std::array<std::uint8_t,10> alpha{};
    const std::array<std::uint8_t,54> beta{};
    const std::array<std::uint8_t,64> shared{};
    constexpr std::string_view name="notifypermissionlist";
    std::string catalog(name);
    for(unsigned row=0;row<65;++row){
        catalog+=row?'|':' ';
        catalog+="permid="+std::to_string(row+1)+" permname=";
        catalog.append(525,'a');
    }
    expect(catalog.size()<=35853,"synthetic permission catalog size");
    catalog.resize(35853,'a');
    ParsedCommandText parsed{};CommandLexicalDiagnostic lexical{};
    expect(classify_incoming_command(catalog,parsed,&lexical).kind==IncomingCommandKind::invalid&&
        lexical.notification==NotificationKind::PermList&&lexical.issue==CommandTextIssue::row_count,
        "live-sized permission catalog exceeds bounded row storage");

    const auto check=[&](std::string_view wire,bool already_confirmed,bool ignore){
        std::array<char,64> body{},command{};
        ClientCommandSession<2,128> session(body);
        CryptoMaterial server;
        MockWire transport;
        expect(server.initialize(alpha,beta,shared)&&
            session.begin_trusted(ClientHandshakeMode::modern,0,100,alpha,beta,shared,
                "clientinit client_nickname=bot")==1&&
            session.poll(1,1,MockWire::send,&transport)==P::sent,"permission catalog setup");
        std::array<std::uint8_t,normal_outgoing_limit> raw{},scratch{};
        std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
        std::array<std::uint8_t,command_text_limit> text{};
        std::uint16_t id=0;
        const auto send=[&](std::string_view bytes,std::uint8_t flags){
            const auto sealed=seal_encrypted_packet(server,Direction::server_to_client,
                Header{id,0,Type::command,flags},Sequence{id,0},
                {reinterpret_cast<const std::uint8_t*>(bytes.data()),bytes.size()},raw);
            expect(sealed&&session.receive(1,2,std::span{raw}.first(*sealed),scratch)==I::admitted,
                "authenticated catalog fragment admitted");
            ++id;
        };
        const auto confirm=[&](){
            send("initserver aclid=7",0);
            expect(session.take(1,2,Type::command,assembled,text).status==O::confirmed&&session.ready(),
                "only authenticated initserver confirms after permission catalog");
        };
        if(already_confirmed)confirm();
        constexpr std::size_t chunk=480;
        constexpr auto fragmented=static_cast<std::uint8_t>(Flag::fragmented);
        for(std::size_t offset=0;offset<wire.size();offset+=chunk){
            const auto part=wire.substr(offset,chunk);
            const auto flags=offset==0||offset+part.size()==wire.size()?fragmented:std::uint8_t{0};
            send(part,flags);
        }
        const auto result=session.take(1,2,Type::command,assembled,text);
        if(ignore){
            expect(result.status==O::ignored&&result.size==0&&!result.response&&session.active()&&
                !session.ready()&&session.queued_acks()==id,
                "bootstrap permission catalog is discarded without confirming or losing ACKs");
            expect(session.request(1,2,"clientinfo",{},1,20,command).status==TrackedSendStatus::not_ready,
                "discarded permission catalog cannot authorize application requests");
            while(session.queued_acks())expect(session.poll(1,2,MockWire::send,&transport)==P::sent,
                "permission catalog ACK committed");
            confirm();
            expect(session.close(1),"permission catalog test close");
        }else{
            expect(result.status==O::failed&&result.issue==SessionCommandIssue::lexical&&
                !session.active(),"unrelated or post-confirmation oversized command fails closed");
        }
    };
    check(catalog,false,true);
    check(catalog,true,false);
    const std::string unrelated="notifycliententerview"+catalog.substr(name.size());
    check(unrelated,false,false);
    std::cout<<"TeaSpeak pre-confirmation permission catalog: authenticated 35853-byte regression PASS\n";
}
}
int main(){try{authenticated_initserver_matrix();bootstrap_permission_catalog();fragmented_bootstrap_handoff();staged_voice_boundary();exercise();tracked_send_integration();outgoing_receive_ack();queued_receive_ack();authenticated_ack_integration();keepalive_session();command_session_owner();std::cout<<"mssv reliable command send tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
