// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_reliable_send.h"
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
}
int main(){try{exercise();std::cout<<"mssv reliable command send tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
