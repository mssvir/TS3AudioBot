// TSLib contributors. Licensed under OSL-3.0.
// Remaining standalone TsCrypt helpers over OpenSSL. Existing packet,
// identity and modern/legacy handshake gates remain authoritative.
#pragma once
#include "mssv/ts_connection_data.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_modern_key.h"
#include "mssv/ts_handshake_fields.h"
namespace mssv::ts {
inline bool verify_signed_client_version(const catalog::SignedVersion& version){
    if(version.base.version.size()>512||version.base.platform.size()>64||version.sign.size()!=88)return false;
    constexpr std::string_view key_b64="UrN1jX0dBE1vulTNLCoYwrVpfITyo+NBuq/twbf9hLw=";
    std::array<std::uint8_t,32> key{};std::array<std::uint8_t,64> signature{};
    auto key_size=handshake_detail::decode(key_b64,key),sig_size=handshake_detail::decode(version.sign,signature);
    if(!key_size||*key_size!=key.size()||!sig_size||*sig_size!=signature.size())return false;
    std::string message;message.reserve(version.base.platform.size()+version.base.version.size());
    for(auto text:{version.base.platform,version.base.version})for(unsigned char c:text){if(c>127)return false;message+=static_cast<char>(c);}
    std::unique_ptr<EVP_PKEY,decltype(&EVP_PKEY_free)> public_key(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519,nullptr,key.data(),key.size()),&EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(),&EVP_MD_CTX_free);
    return public_key&&context&&EVP_DigestVerifyInit(context.get(),nullptr,nullptr,nullptr,public_key.get())==1&&
        EVP_DigestVerify(context.get(),signature.data(),signature.size(),
            reinterpret_cast<const unsigned char*>(message.data()),message.size())==1;
}
template<std::size_t N>
inline std::optional<std::array<std::uint8_t,N>> native_hash(std::span<const std::uint8_t> data,const EVP_MD* md){
    std::array<std::uint8_t,N> result{};unsigned length=0;
    if(!md||EVP_MD_get_size(md)!=static_cast<int>(N)||EVP_Digest(data.data(),data.size(),result.data(),&length,md,nullptr)!=1||length!=N)return {};
    return result;
}
inline auto native_hash_sha1(std::span<const std::uint8_t> data){return native_hash<20>(data,EVP_sha1());}
inline auto native_hash_sha256(std::span<const std::uint8_t> data){return native_hash<32>(data,EVP_sha256());}
inline auto native_hash_sha512(std::span<const std::uint8_t> data){return native_hash<64>(data,EVP_sha512());}
}
