// TSLib contributors. Licensed under OSL-3.0.
// Owned packet model for managed Packet<TDir>. Authentication and
// retransmission remain in the existing codec and owner queues.
#pragma once
#include "mssv/ts_packet.h"
#include <algorithm>
#include <vector>
namespace mssv::ts {
template<Direction D>
class NativeOwnedPacket {
    static_assert(D==Direction::server_to_client||D==Direction::client_to_server);
    Header header_{};
    std::uint32_t generation_=0;
    std::vector<std::uint8_t> raw_,data_;
    bool has_plaintext_=false;
public:
    static constexpr bool from_server=D==Direction::server_to_client;
    static constexpr std::size_t header_length=header_size(D);
    static std::optional<NativeOwnedPacket> from_plain(std::span<const std::uint8_t> payload,Header h,std::uint32_t generation){
        if(payload.size()>receive_buffer_limit-mac_size-header_length)return {};
        std::array<std::uint8_t,header_length> encoded{};if(!encode_header(D,h,encoded))return {};
        NativeOwnedPacket p;p.header_=h;p.generation_=generation;p.data_.assign(payload.begin(),payload.end());p.has_plaintext_=true;return p;
    }
    static std::optional<NativeOwnedPacket> from_raw(std::span<const std::uint8_t> wire){
        auto view=parse_datagram(D,wire);if(!view)return {};
        NativeOwnedPacket p;p.header_=view->header;p.raw_.assign(wire.begin(),wire.end());return p;
    }
    const Header& header()const noexcept{return header_;}
    std::uint32_t generation()const noexcept{return generation_;}
    std::span<const std::uint8_t> raw()const noexcept{return raw_;}
    std::optional<std::span<const std::uint8_t>> data()const noexcept{
        if(!has_plaintext_)return {};return std::span<const std::uint8_t>(data_);
    }
    bool build_header(std::span<std::uint8_t> out)const noexcept{return encode_header(D,header_,out);}
    bool has(Flag flag)const noexcept{return header_.has(flag);}
    // Only the authenticated session codec may call this with verified
    // plaintext and the exact admitted generation, never on a raw parse.
    bool publish_verified(std::uint32_t generation,std::span<const std::uint8_t> plain){
        auto view=parse_datagram(D,raw_);
        if(has_plaintext_||!view||plain.size()!=view->payload.size())return false;
        data_.assign(plain.begin(),plain.end());generation_=generation;has_plaintext_=true;return true;
    }
};
}
