// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_send.h"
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
    std::span<const std::uint8_t> shared) noexcept
{
    if(ready())return false;
    reset();
    if(direction!=Direction::server_to_client&&direction!=Direction::client_to_server)return false;
    if(start!=SendStart::zero&&start!=SendStart::legacy_client&&start!=SendStart::modern_client)
        return false;
    if(start!=SendStart::zero&&direction!=Direction::client_to_server)return false;
    if(!material_.initialize(alpha,beta,shared))return false;
    if(start!=SendStart::zero&&!sequences_.skip_legacy_client_init()){reset();return false;}
    if(start==SendStart::modern_client&&!sequences_.take(Type::command)){reset();return false;}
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
std::optional<StagedPacket> SessionSender::pending() const noexcept
{
    if(!ready()||!size_)return std::nullopt;
    return StagedPacket{header_,sequence_,std::span{wire_}.first(size_)};
}
bool SessionSender::mark_sent() noexcept
{
    if(!size_)return false;
    clear_pending();return true;
}
} // namespace mssv::ts
