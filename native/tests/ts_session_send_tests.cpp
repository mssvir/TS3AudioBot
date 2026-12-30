// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_send.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void voice_staging()
{
    SessionSender sender;CryptoMaterial receiver;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const std::array<std::uint8_t,2> audio{0xaa,0xbb};
    const std::array<std::uint16_t,1> clients{42};
    const auto dir=Direction::client_to_server;
    expect(!sender.stage_voice(7,VoiceCodec::opus_music,audio),"inactive voice");
    expect(sender.initialize(dir,SendStart::modern_client,alpha,beta,shared)&&
        receiver.initialize(alpha,beta,shared),"voice init");
    expect(!sender.stage_voice(7,static_cast<VoiceCodec>(127),audio),"invalid before counter");
    expect(sender.stage_voice(7,VoiceCodec::opus_music,audio),"voice stage");
    const auto first=sender.pending();
    expect(first&&first->sequence.id==0&&first->header.has(Flag::unencrypted),"voice id zero");
    const auto v=open_plain_packet(receiver,dir,first->wire);
    expect(v&&v->payload.size()==5&&read_be16(v->payload.data())==v->header.packet_id&&
        v->payload[2]==5&&v->payload[3]==0xaa,"voice wire");
    expect(!sender.stage_whisper(7,VoiceCodec::opus_voice,{},clients,audio)&&
        sender.pending()->sequence.id==0,"pending retained");
    expect(sender.mark_sent()&&sender.stage_voice(7,VoiceCodec::opus_music,audio)&&
        sender.pending()->sequence.id==1&&sender.mark_sent(),"next voice");
    expect(sender.stage_whisper(7,VoiceCodec::opus_voice,{},clients,audio)&&
        sender.pending()->sequence.id==0&&sender.mark_sent(),"separate whisper lane");
    expect(sender.stage_group_whisper(7,VoiceCodec::opus_music,WhisperGroupType::all_clients,
        WhisperGroupTarget::all_channels,0,audio),"group whisper");
    const auto group=sender.pending();
    expect(group&&group->sequence.id==1&&group->header.has(Flag::new_protocol)&&
        group->header.has(Flag::unencrypted),"group flags and shared whisper lane");
    const auto g=open_plain_packet(receiver,dir,group->wire);
    expect(g&&read_be16(g->payload.data())==1&&g->payload[3]==3,"group wire");
    expect(sender.mark_sent()&&sender.stage(Type::command,0x20,7,audio)&&
        sender.pending()->sequence.id==2,"command lane unchanged");
}
// Track retirement must never reuse a reserved sequence or discard control traffic.
void discard_voice_staging()
{
    SessionSender sender;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const std::array<std::uint8_t,2> audio{0xaa,0xbb};
    const std::array<std::uint16_t,1> clients{42};
    const auto dir=Direction::client_to_server;
    expect(!sender.discard_staged_voice(),"inactive discard rejected");
    expect(sender.initialize(dir,SendStart::modern_client,alpha,beta,shared),"discard init");
    expect(!sender.discard_staged_voice(),"empty discard rejected");
    expect(sender.stage_voice(7,VoiceCodec::opus_music,audio),"old track staged");
    expect(sender.pending()&&sender.pending()->sequence.id==0,"old voice sequence");
    expect(sender.discard_staged_voice()&&!sender.pending()&&!sender.discard_staged_voice(),
        "discard exactly once");
    expect(sender.stage_voice(7,VoiceCodec::opus_music,audio)&&
        sender.pending()->sequence.id==1&&sender.mark_sent(),"discarded voice sequence not reused");
    expect(sender.stage_whisper(7,VoiceCodec::opus_voice,{},clients,audio)&&
        sender.pending()->sequence.id==0&&sender.discard_staged_voice(),"discard whisper");
    expect(sender.stage_group_whisper(7,VoiceCodec::opus_music,WhisperGroupType::all_clients,
        WhisperGroupTarget::all_channels,0,audio)&&sender.pending()->sequence.id==1&&
        sender.discard_staged_voice(),"group whisper shares monotonic sequence");
    expect(sender.stage_whisper(7,VoiceCodec::opus_voice,{},clients,audio)&&
        sender.pending()->sequence.id==2&&sender.mark_sent(),"discarded whisper sequence not reused");
    expect(sender.stage(Type::command,0,7,audio),"command staged");
    const auto command=sender.pending();
    expect(command.has_value(),"command pending");
    std::array<std::uint8_t,64> bytes{};
    const auto length=command->wire.size();
    expect(length<=bytes.size(),"command fixture capacity");
    std::copy(command->wire.begin(),command->wire.end(),bytes.begin());
    expect(!sender.discard_staged_voice(),"voice discard rejects command");
    const auto retained=sender.pending();
    expect(retained&&retained->header.type==Type::command&&
        retained->sequence.id==command->sequence.id&&retained->sequence.generation==command->sequence.generation&&
        retained->wire.size()==length&&std::equal(retained->wire.begin(),retained->wire.end(),bytes.begin())&&
        sender.mark_sent(),"pending command bytes and sequence preserved");
    expect(sender.stage_ping(7)&&!sender.discard_staged_voice()&&
        sender.pending()->header.type==Type::ping&&sender.mark_sent(),"pending ping preserved");
}
void control_staging()
{
    SessionSender sender;CryptoMaterial receiver;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const auto dir=Direction::client_to_server;
    expect(!sender.stage_ping(7),"inactive control");
    expect(sender.initialize(dir,SendStart::modern_client,alpha,beta,shared)&&
        receiver.initialize(alpha,beta,shared),"control init");
    expect(sender.stage_ping(7),"ping stage");
    const auto p=sender.pending();
    const auto decoded=open_plain_packet(receiver,dir,p->wire);
    expect(decoded&&decoded->header.type==Type::ping&&decoded->payload.empty()&&
        p->sequence.id==0&&!sender.stage_ack_low(7,42),"ping immutable pending");
    expect(sender.mark_sent(),"ping committed");
    DatagramView incoming{{42,0,Type::ping,static_cast<std::uint8_t>(Flag::unencrypted)},{},{},{}};
    incoming.header.flags=0;
    expect(!sender.stage_pong(7,incoming),"invalid ping flags");
    incoming.header.flags=static_cast<std::uint8_t>(Flag::unencrypted);
    expect(sender.stage_pong(7,incoming),"pong stage");
    const auto pong=sender.pending();
    const auto echo=open_plain_packet(receiver,dir,pong->wire);
    expect(echo&&echo->header.type==Type::pong&&echo->payload.size()==2&&
        read_be16(echo->payload.data())==42&&pong->sequence.id==0,"pong wire");
    expect(sender.mark_sent()&&sender.stage_ack_low(7,0xabcd),"ack-low stage");
    const auto ack=open_plain_packet(receiver,dir,sender.pending()->wire);
    expect(ack&&ack->header.type==Type::ack_low&&ack->payload.size()==2&&
        read_be16(ack->payload.data())==0xabcd,"ack-low wire");
    expect(sender.mark_sent()&&sender.stage_ping(7)&&sender.pending()->sequence.id==1,"ping lane");
}
void exercise()
{
    SessionSender sender;CryptoMaterial receiver;
    const std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    const std::array<std::uint8_t,2> payload{1,2};
    const auto direction=Direction::client_to_server;
    expect(!sender.stage(Type::command,0,0,payload),"inactive");
    expect(!sender.initialize(Direction::server_to_client,SendStart::modern_client,alpha,beta,shared),
        "invalid starting counter");
    expect(sender.initialize(direction,SendStart::modern_client,alpha,beta,shared)&&
        receiver.initialize(alpha,beta,shared),"initialize");
    expect(!sender.initialize(direction,SendStart::zero,alpha,beta,shared),"active reinit rejected");
    expect(!sender.stage(Type::init1,0,0,payload)&&
        !sender.stage(Type::command,0x80,0,payload),"no plaintext path");
    std::array<std::uint8_t,488> oversized{};
    expect(!sender.stage(Type::command,0,0,oversized),"invalid size before sequence reservation");
    expect(sender.stage(Type::command,0x20,7,payload),"first session command");
    const auto p=sender.pending();
    expect(p&&p->sequence.id==2&&p->sequence.generation==0&&p->header.client_id==7,"modern ID");
    std::array<std::uint8_t,32> cached{};
    std::copy(p->wire.begin(),p->wire.end(),cached.begin());
    expect(!sender.stage(Type::command,0,7,payload)&&
        std::equal(p->wire.begin(),p->wire.end(),cached.begin()),"blocked transport retains exact wire");
    std::array<std::uint8_t,2> plain{};
    expect(open_encrypted_packet(receiver,direction,0,p->wire,plain)&&plain==payload,"decrypt");
    expect(sender.mark_sent()&&!sender.pending()&&!sender.mark_sent(),"commit once");
    expect(sender.stage(Type::ack,0,7,payload)&&sender.pending()->sequence.id==0&&sender.mark_sent(),
        "separate lane");
    expect(sender.stage(Type::command,0x20,7,payload)&&sender.pending()->sequence.id==3,
        "next command ID");
    sender.reset();shared[0]=1;
    expect(sender.initialize(direction,SendStart::legacy_client,alpha,beta,shared)&&
        sender.stage(Type::command,0,0,payload)&&sender.pending()->sequence.id==1,"legacy counter");
    sender.reset();expect(!sender.ready()&&!sender.pending(),"teardown");
}
}
int main(){try{voice_staging();discard_voice_staging();control_staging();exercise();std::cout<<"mssv session send tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
