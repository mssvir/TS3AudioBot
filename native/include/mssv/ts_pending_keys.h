// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_PENDING_KEYS_H
#define MSSV_TS_PENDING_KEYS_H
#include "mssv/ts_client_lifecycle.h"
#include "mssv/ts_crypto.h"
#include <openssl/crypto.h>

namespace mssv::ts {
// Serialized owner of pending negotiated inputs. No copy, move or raw
// accessor. Only the synchronous activation callback may borrow them.
// This container does not establish trust or prove a clientek send.
class PendingSessionKeys final {
public:
    PendingSessionKeys()=default;
    ~PendingSessionKeys() noexcept {reset();}
    PendingSessionKeys(const PendingSessionKeys&)=delete;
    PendingSessionKeys& operator=(const PendingSessionKeys&)=delete;
    void reset() noexcept
    {
        OPENSSL_cleanse(alpha_.data(),alpha_.size());
        OPENSSL_cleanse(beta_.data(),beta_.size());
        OPENSSL_cleanse(shared_.data(),shared_.size());
        beta_size_=0;
    }
    [[nodiscard]] bool ready() const noexcept {return beta_size_!=0;}
    // An already prepared attempt cannot be overwritten.
    [[nodiscard]] bool initialize(std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared) noexcept
    {
        if(ready()||alpha.size()!=alpha_.size()||(beta.size()!=10&&beta.size()!=54)||
            shared.size()!=alpha_.size()+beta.size())return false;
        std::copy(alpha.begin(),alpha.end(),alpha_.begin());
        std::copy(beta.begin(),beta.end(),beta_.begin());
        std::copy(shared.begin(),shared.end(),shared_.begin());
        beta_size_=beta.size();return true;
    }
    [[nodiscard]] std::optional<ClientHandshakeMode> mode() const noexcept
    {
        if(!ready())return std::nullopt;
        return beta_size_==10?ClientHandshakeMode::legacy:ClientHandshakeMode::modern;
    }
    // Check possession of this attempt's negotiated key without exposing
    // pending material or consuming it. Public bootstrap ACKs cannot pass.
    [[nodiscard]] bool verifies_clientek_ack(std::span<const std::uint8_t> raw) const noexcept
    {
        if(mode()!=ClientHandshakeMode::modern)return false;
        const auto packet=parse_datagram(Direction::server_to_client,raw);
        if(!packet||packet->header.type!=Type::ack||packet->header.packet_id>127||
            (packet->header.flags&~static_cast<unsigned>(Flag::new_protocol))!=0||
            packet->payload.size()!=2)return false;
        CryptoMaterial material;
        if(!material.initialize(alpha_,std::span{beta_}.first(beta_size_),
            std::span{shared_}.first(alpha_.size()+beta_size_)))return false;
        std::array<std::uint8_t,2> plaintext{};
        return open_encrypted_packet(material,Direction::server_to_client,0,raw,plaintext)&&
            read_be16(plaintext.data())==1;
    }
    // Consume on success OR failure. Callback must not retain spans,
    // reenter this object, or throw. Call only after transport/phase checks.
    template<class Activate>
    [[nodiscard]] std::optional<std::uint64_t> consume(Activate&& activate) noexcept
    {
        if(!ready())return std::nullopt;
        const auto size=beta_size_;
        const auto selected=*mode();
        beta_size_=0;
        const auto result=activate(selected,std::span<const std::uint8_t>(alpha_),
            std::span<const std::uint8_t>(beta_).first(size),
            std::span<const std::uint8_t>(shared_).first(alpha_.size()+size));
        reset();return result;
    }
private:
    std::array<std::uint8_t,10> alpha_{};
    std::array<std::uint8_t,54> beta_{};
    std::array<std::uint8_t,64> shared_{};
    std::size_t beta_size_=0;
};
} // namespace mssv::ts
#endif
