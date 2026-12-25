// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_license.h"
#include "mssv/ts_identity.h"
#include <openssl/evp.h>
#include <algorithm>

namespace mssv::ts {
namespace {
constexpr std::size_t fixed_size=42;
std::uint32_t read32(std::span<const std::uint8_t> data,std::size_t offset) noexcept
{
    std::uint32_t value=0;
    for(std::size_t i=0;i<4;++i)value=(value<<8)|data[offset+i];
    return value;
}
}
bool parse_license(std::span<const std::uint8_t> data,UnverifiedLicenseChain& out) noexcept
{
    out={};
    if(data.empty()||data.size()>max_license_size||data[0]!=1)return false;
    UnverifiedLicenseChain parsed{};
    std::size_t cursor=1;
    while(cursor<data.size()){
        if(parsed.count==parsed.blocks.size())return false;
        const auto remaining=data.subspan(cursor);
        if(remaining.size()<fixed_size||remaining[0]!=0)return false;
        LicenseBlock block{};
        std::size_t issuer=0;
        switch(remaining[33]){
        case 0:
            block.type=LicenseBlockType::intermediate;issuer=46;break;
        case 2:
            block.type=LicenseBlockType::server;issuer=47;
            if(remaining.size()<issuer||remaining[42]>10)return false;
            block.server_type=remaining[42];break;
        case 32:
            block.type=LicenseBlockType::ephemeral;break;
        default:return false;
        }
        std::size_t consumed=fixed_size;
        if(issuer!=0){
            if(remaining.size()<=issuer)return false;
            const auto tail=remaining.subspan(issuer);
            const auto end=std::find(tail.begin(),tail.end(),0);
            if(end==tail.end())return false;
            block.issuer_offset=cursor+issuer;
            block.issuer_size=static_cast<std::size_t>(end-tail.begin());
            consumed=issuer+block.issuer_size+1;
        }
        block.not_before=license_epoch+read32(remaining,34);
        block.not_after=license_epoch+read32(remaining,38);
        if(block.not_after<block.not_before)return false;
        std::copy_n(remaining.begin()+1,block.key.size(),block.key.begin());
        std::array<std::uint8_t,64> digest{};
        unsigned length=0;
        // Exact managed data[1..allLen], excluding the key-kind byte.
        if(EVP_Digest(remaining.data()+1,consumed-1,digest.data(),&length,EVP_sha512(),nullptr)!=1||
            length!=digest.size())return false;
        std::copy_n(digest.begin(),block.hash.size(),block.hash.begin());
        parsed.blocks[parsed.count++]=block;
        cursor+=consumed;
    }
    out=parsed;
    return true;
}
bool verify_license_proof(std::span<const std::uint8_t> public_der,
    std::span<const std::uint8_t> license,std::span<const std::uint8_t> proof) noexcept
{
    if(license.empty()||license.size()>max_license_size||proof.empty()||proof.size()>72)return false;
    PublicPoint point{};
    return Identity::parse_public_der(public_der,point)&&Identity::verify(point,license,proof);
}
bool verify_pinned_license(std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> proof,std::uint64_t unix_seconds,
    UnverifiedLicenseChain& out) noexcept
{
    out={};
    if(license.empty()||license.size()>max_license_size||proof.empty()||proof.size()>72)
        return false;
    PublicPoint point{};
    if(!Identity::parse_public_der(presented_der,point)||
        !std::equal(point.begin(),point.end(),pinned_point.begin()))return false;
    UnverifiedLicenseChain parsed{};
    if(!parse_license(license,parsed)||parsed.count==0)return false;
    for(std::size_t i=0;i<parsed.count;++i){
        const auto& b=parsed.blocks[i];
        if(unix_seconds<b.not_before||unix_seconds>b.not_after)return false;
    }
    if(!Identity::verify(point,license,proof))return false;
    out=parsed;return true;
}
} // namespace mssv::ts
