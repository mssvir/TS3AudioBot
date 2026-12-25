// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_send.h"
#include "mssv/ts_rtt.h"
#include <openssl/crypto.h>

namespace mssv::ts {
SessionSender::~SessionSender() noexcept {reset();}
void SessionSender::clear_pending() noexcept
{
    OPENSSL_cleanse(wire_.data(),wire_.size());size_=0;header_={};sequence_={};
}
void SessionSender::reset() noexcept
{
    material_.reset();sequences_.reset();clear_pending();
    direction_=Direction::server_to_client;
}
bool SessionSender::initialize(Direction direction,SendStart start,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    std::span<const std::uint8_t> shared,std::uint16_t initial_ack_committed) noexcept
{
    if(ready())return false;
    reset();
    if(direction!=Direction::server_to_client&&direction!=Direction::client_to_server)return false;
    if(start!=SendStart::zero&&start!=SendStart::legacy_client&&start!=SendStart::modern_client)
        return false;
    if(start!=SendStart::zero&&direction!=Direction::client_to_server)return false;
    if(initial_ack_committed>32||(initial_ack_committed&&start==SendStart::zero))return false;
    if(!material_.initialize(alpha,beta,shared))return false;
    if(start!=SendStart::zero&&!sequences_.skip_legacy_client_init()){reset();return false;}
    if(start==SendStart::modern_client&&!sequences_.take(Type::command)){reset();return false;}
    // Bootstrap ACK ID 0 was actually sent before the key transition.
    for(std::uint16_t i=0;i<initial_ack_committed;++i)
        if(!sequences_.take(Type::ack)){reset();return false;}
    direction_=direction;return true;
}
bool SessionSender::stage(Type type,std::uint8_t flags,std::uint16_t client_id,
    std::span<const std::uint8_t> payload) noexcept
{
    if(!ready()||size_||!valid(type)||type==Type::init1||
        (flags&0x8f)!=0||(direction_==Direction::server_to_client&&client_id!=0))return false;
    const auto limit=type==Type::voice_whisper?receive_buffer_limit:normal_outgoing_limit;
    if(payload.size()>limit-mac_size-header_size(direction_))return false;
    const auto seq=sequences_.take(type);
    if(!seq){reset();return false;}
    const Header header{seq->id,client_id,type,flags};
    const auto size=seal_encrypted_packet(material_,direction_,header,*seq,payload,wire_);
    if(!size){reset();return false;}
    size_=*size;header_=header;sequence_=*seq;return true;
}
bool SessionSender::can_stage_voice() const noexcept
{
    return ready()&&!size_&&direction_==Direction::client_to_server;
}
bool SessionSender::stage_voice_bytes(Type type,std::uint8_t flags,std::uint16_t client_id,
    std::span<std::uint8_t> payload) noexcept
{
    const auto seq=sequences_.take(type);
    if(!seq){reset();return false;}
    write_be16(payload.data(),seq->id);
    const Header header{seq->id,client_id,type,
        static_cast<std::uint8_t>(flags|static_cast<std::uint8_t>(Flag::unencrypted))};
    const auto size=seal_plain_packet(material_,direction_,header,payload,wire_);
    if(!size){reset();return false;}
    size_=*size;header_=header;sequence_=*seq;return true;
}
bool SessionSender::stage_voice(std::uint16_t client_id,VoiceCodec codec,
    std::span<const std::uint8_t> audio) noexcept
{
    if(!can_stage_voice())return false;
    std::array<std::uint8_t,voice_payload_limit> payload{};
    const auto size=build_voice_payload(0,codec,audio,payload);
    return size&&stage_voice_bytes(Type::voice,0,client_id,std::span{payload}.first(*size));
}
bool SessionSender::stage_whisper(std::uint16_t client_id,VoiceCodec codec,
    std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
    std::span<const std::uint8_t> audio) noexcept
{
    if(!can_stage_voice())return false;
    std::array<std::uint8_t,whisper_payload_limit> payload{};
    const auto size=build_whisper_payload(0,codec,channels,clients,audio,payload);
    return size&&stage_voice_bytes(Type::voice_whisper,0,client_id,std::span{payload}.first(*size));
}
bool SessionSender::stage_group_whisper(std::uint16_t client_id,VoiceCodec codec,
    WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
    std::span<const std::uint8_t> audio) noexcept
{
    if(!can_stage_voice())return false;
    std::array<std::uint8_t,whisper_payload_limit> payload{};
    const auto size=build_group_whisper_payload(0,codec,type,target,target_id,audio,payload);
    return size&&stage_voice_bytes(Type::voice_whisper,static_cast<std::uint8_t>(Flag::new_protocol),
        client_id,std::span{payload}.first(*size));
}
bool SessionSender::stage_control(Type type,std::uint16_t client_id,
    std::span<const std::uint8_t> payload) noexcept
{
    if(!ready()||size_||(direction_==Direction::server_to_client&&client_id!=0))return false;
    const auto seq=sequences_.take(type);
    if(!seq){reset();return false;}
    const Header header{seq->id,client_id,type,static_cast<std::uint8_t>(Flag::unencrypted)};
    const auto size=seal_plain_packet(material_,direction_,header,payload,wire_);
    if(!size){reset();return false;}
    size_=*size;header_=header;sequence_=*seq;return true;
}
bool SessionSender::stage_ping(std::uint16_t client_id) noexcept
{return stage_control(Type::ping,client_id,{});}
bool SessionSender::stage_pong(std::uint16_t client_id,const DatagramView& ping) noexcept
{
    const auto payload=make_pong_payload(ping);
    return payload&&stage_control(Type::pong,client_id,*payload);
}
bool SessionSender::stage_ack_low(std::uint16_t client_id,std::uint16_t acknowledged_id) noexcept
{
    const auto payload=encode_ack(acknowledged_id);
    return stage_control(Type::ack_low,client_id,payload);
}
std::optional<StagedPacket> SessionSender::pending() const noexcept
{
    if(!ready()||!size_)return std::nullopt;
    return StagedPacket{header_,sequence_,std::span{wire_}.first(size_)};
}
bool SessionSender::discard_staged_voice() noexcept
{
    if(!size_||direction_!=Direction::client_to_server||
        (header_.type!=Type::voice&&header_.type!=Type::voice_whisper))return false;
    clear_pending();return true;
}
bool SessionSender::mark_sent() noexcept
{
    if(!size_)return false;
    clear_pending();return true;
}
} // namespace mssv::ts
