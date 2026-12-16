// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_receive.h"
#include <openssl/crypto.h>

namespace mssv::ts {
void SessionReceiver::reset() noexcept
{
    material_.reset();
    for(auto& lane:lanes_)lane.reset();
    direction_=Direction::server_to_client;
}
bool SessionReceiver::initialize(Direction direction,std::span<const std::uint8_t> alpha,
    std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared) noexcept
{
    // Do not accidentally clear replay state for an active session.
    if(ready())return false;
    reset();
    if(direction!=Direction::server_to_client&&direction!=Direction::client_to_server)return false;
    if(!material_.initialize(alpha,beta,shared))return false;
    direction_=direction;return true;
}
std::optional<Sequence> SessionReceiver::highest(Type type) const noexcept
{
    if(!ready()||!valid(type)||type==Type::init1)return std::nullopt;
    return lanes_[static_cast<std::size_t>(type)].highest();
}
SessionReceiveResult SessionReceiver::receive(std::uint32_t candidate_generation,
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
    ReceiveAdmission admit,void* context) noexcept
{
    if(!ready()||!admit||byte_spans_overlap(raw,scratch))return {};
    const auto packet=open_encrypted_packet(material_,direction_,candidate_generation,raw,scratch);
    if(!packet)return {};
    struct Wipe {
        std::span<std::uint8_t> bytes;
        ~Wipe(){if(!bytes.empty())OPENSSL_cleanse(bytes.data(),bytes.size());}
    } wipe{scratch.first(packet->size)};
    auto& lane=lanes_[static_cast<std::size_t>(packet->header.type)];
    const Sequence sequence{packet->header.packet_id,packet->generation};
    using Status=AuthenticatedReplayWindow<128>::Status;
    const auto classification=lane.classify(sequence);
    if(classification==Status::duplicate)return {ReceiveStatus::authenticated_duplicate,packet};
    if(classification==Status::too_old)return {ReceiveStatus::authenticated_old,packet};
    if(!admit(context,*packet,std::span<const std::uint8_t>(wipe.bytes)))
        return {ReceiveStatus::not_admitted,packet};
    // Serialized non-reentrant owner: the classification cannot change
    // during the synchronous admission operation.
    if(lane.commit_authenticated(sequence)!=Status::fresh)
        return {ReceiveStatus::rejected,{}};
    return {ReceiveStatus::admitted,packet};
}

SessionReceiveResult SessionReceiver::receive_bounded(
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
    std::uint16_t forward_limit,std::uint16_t backward_limit,
    ReceiveAdmission admit,void* context) noexcept
{
    if(!ready()||!admit)return {};
    const auto view=parse_datagram(direction_,raw);
    if(!view||view->header.type==Type::init1||view->header.has(Flag::unencrypted))return {};
    const auto candidate=bounded_receive_candidate(highest(view->header.type),
        view->header.packet_id,forward_limit,backward_limit);
    if(!candidate)return {};
    return receive(candidate->generation,raw,scratch,admit,context);
}
} // namespace mssv::ts
