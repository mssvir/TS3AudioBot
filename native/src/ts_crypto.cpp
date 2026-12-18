// Licensed under the Open Software License v. 3.0.
// TeamSpeak material derivation follows TSLib/Full/TsCrypt.cs.
// EAX uses OpenSSL's AES-CMAC and AES-CTR primitives (domain separation).
#include "mssv/ts_crypto.h"
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/params.h>
#include <algorithm>
#include <memory>

namespace mssv::ts {
namespace {
template<class T, void(*Free)(T*)>
using Owner = std::unique_ptr<T,decltype(Free)>;

bool cmac(EVP_MAC* algorithm, const Block& key, std::uint8_t domain,
          std::span<const std::uint8_t> data, Block& result) noexcept
{
    Owner<EVP_MAC_CTX,EVP_MAC_CTX_free> ctx(EVP_MAC_CTX_new(algorithm),EVP_MAC_CTX_free);
    if (!ctx) return false;
    char cipher[]="AES-128-CBC";
    OSSL_PARAM params[]={OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_CIPHER,cipher,0),
                         OSSL_PARAM_construct_end()};
    Block prefix{};
    prefix.back()=domain;
    std::size_t written=0;
    return EVP_MAC_init(ctx.get(),key.data(),key.size(),params)==1 &&
        EVP_MAC_update(ctx.get(),prefix.data(),prefix.size())==1 &&
        (data.empty() || EVP_MAC_update(ctx.get(),data.data(),data.size())==1) &&
        EVP_MAC_final(ctx.get(),result.data(),&written,result.size())==1 &&
        written==result.size();
}
bool ctr(const Block& key,const Block& iv,std::span<const std::uint8_t> input,
         std::span<std::uint8_t> output) noexcept
{
    Owner<EVP_CIPHER_CTX,EVP_CIPHER_CTX_free> ctx(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);
    if (!ctx || EVP_EncryptInit_ex(ctx.get(),EVP_aes_128_ctr(),nullptr,key.data(),iv.data())!=1)
        return false;
    int written=0,tail=0;
    Block scratch{};
    if (!input.empty() &&
        (EVP_EncryptUpdate(ctx.get(),output.data(),&written,input.data(),
            static_cast<int>(input.size()))!=1 || written!=static_cast<int>(input.size())))
        return false;
    return EVP_EncryptFinal_ex(ctx.get(),scratch.data(),&tail)==1 && tail==0;
}
bool bounds(std::span<const std::uint8_t> h,std::size_t n,std::size_t out) noexcept
{
    return h.size()<=receive_buffer_limit && n<=receive_buffer_limit && out>=n;
}
Tag combine(const Block& n,const Block& h,const Block& c) noexcept
{
    Tag result{};
    for (std::size_t i=0;i<result.size();++i) result[i]=n[i]^h[i]^c[i];
    return result;
}
bool digest(const EVP_MD* md,std::span<const std::uint8_t> input,
            std::span<std::uint8_t> output) noexcept
{
    unsigned n=0;
    return EVP_Digest(input.data(),input.size(),output.data(),&n,md,nullptr)==1 && n==output.size();
}
}

KeyNonce::~KeyNonce() noexcept
{
    OPENSSL_cleanse(key.data(),key.size());
    OPENSSL_cleanse(nonce.data(),nonce.size());
}
bool eax_seal(const KeyNonce& material,std::span<const std::uint8_t> header,
    std::span<const std::uint8_t> plaintext,std::span<std::uint8_t> ciphertext,Tag& tag) noexcept
{
    if (!bounds(header,plaintext.size(),ciphertext.size())) return false;
    const auto output=ciphertext.first(plaintext.size());
    if(byte_spans_overlap(output,header)||byte_spans_overlap(output,plaintext)||
        byte_spans_overlap(output,tag)||byte_spans_overlap(header,tag)||
        byte_spans_overlap(plaintext,tag))return false;
    tag.fill(0);
    Owner<EVP_MAC,EVP_MAC_free> algorithm(EVP_MAC_fetch(nullptr,"CMAC",nullptr),EVP_MAC_free);
    Block n{},h{},c{};
    if (!algorithm || !cmac(algorithm.get(),material.key,0,material.nonce,n) ||
        !cmac(algorithm.get(),material.key,1,header,h) ||
        !ctr(material.key,n,plaintext,ciphertext) ||
        !cmac(algorithm.get(),material.key,2,ciphertext.first(plaintext.size()),c)) {
        if (!plaintext.empty()) OPENSSL_cleanse(ciphertext.data(),plaintext.size());
        return false;
    }
    tag=combine(n,h,c);
    return true;
}
bool eax_open(const KeyNonce& material,std::span<const std::uint8_t> header,
    std::span<const std::uint8_t> ciphertext,const Tag& tag,std::span<std::uint8_t> plaintext) noexcept
{
    if (!bounds(header,ciphertext.size(),plaintext.size())) return false;
    const auto output=plaintext.first(ciphertext.size());
    if(byte_spans_overlap(output,header)||byte_spans_overlap(output,ciphertext)||
        byte_spans_overlap(output,tag))return false;
    Owner<EVP_MAC,EVP_MAC_free> algorithm(EVP_MAC_fetch(nullptr,"CMAC",nullptr),EVP_MAC_free);
    Block n{},h{},c{};
    if (!algorithm || !cmac(algorithm.get(),material.key,0,material.nonce,n) ||
        !cmac(algorithm.get(),material.key,1,header,h) ||
        !cmac(algorithm.get(),material.key,2,ciphertext,c)) return false;
    const auto expected=combine(n,h,c);
    if (CRYPTO_memcmp(expected.data(),tag.data(),tag.size())!=0) return false;
    if (!ctr(material.key,n,ciphertext,plaintext)) {
        if (!ciphertext.empty()) OPENSSL_cleanse(plaintext.data(),ciphertext.size());
        return false;
    }
    return true;
}

CryptoMaterial::~CryptoMaterial() noexcept { reset(); }
void CryptoMaterial::reset() noexcept
{
    OPENSSL_cleanse(iv_.data(),iv_.size());
    OPENSSL_cleanse(signature_.data(),signature_.size());
    size_=0;
}
bool CryptoMaterial::initialize(std::span<const std::uint8_t> alpha,
    std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared) noexcept
{
    reset();
    if (alpha.size()!=10 || (beta.size()!=10 && beta.size()!=54) ||
        shared.size()<10+beta.size()) return false;
    const auto size=10+beta.size();
    for(std::size_t i=0;i<10;++i) iv_[i]=alpha[i]^shared[i];
    for(std::size_t i=0;i<beta.size();++i) iv_[10+i]=beta[i]^shared[10+i];
    std::array<std::uint8_t,20> sha{};
    if (!digest(EVP_sha1(),std::span{iv_}.first(size),sha)) { reset(); return false; }
    std::copy_n(sha.begin(),signature_.size(),signature_.begin());
    OPENSSL_cleanse(sha.data(),sha.size());
    size_=size;
    return true;
}
bool CryptoMaterial::derive(Direction direction,Type type,Sequence seq,KeyNonce& out) const noexcept
{
    OPENSSL_cleanse(out.key.data(),out.key.size());
    OPENSSL_cleanse(out.nonce.data(),out.nonce.size());
    if (!ready() || !valid(type) ||
        (direction!=Direction::server_to_client && direction!=Direction::client_to_server)) return false;
    std::array<std::uint8_t,70> input{};
    input[0]=direction==Direction::server_to_client?0x30:0x31;
    input[1]=static_cast<std::uint8_t>(type);
    for(unsigned i=0;i<4;++i) input[2+i]=static_cast<std::uint8_t>(seq.generation>>(24-8*i));
    std::copy_n(iv_.begin(),size_,input.begin()+6);
    std::array<std::uint8_t,32> hash{};
    const bool ok=digest(EVP_sha256(),std::span{input}.first(size_+6),hash);
    if (ok) {
        std::copy_n(hash.begin(),16,out.key.begin());
        std::copy_n(hash.begin()+16,16,out.nonce.begin());
        out.key[0]^=static_cast<std::uint8_t>(seq.id>>8);
        out.key[1]^=static_cast<std::uint8_t>(seq.id);
    }
    OPENSSL_cleanse(input.data(),input.size());
    OPENSSL_cleanse(hash.data(),hash.size());
    return ok;
}
bool CryptoMaterial::signature(Tag& out) const noexcept
{
    out=ready()?signature_:Tag{};
    return ready();
}
std::optional<std::size_t> seal_encrypted_packet(
    const CryptoMaterial& material,Direction direction,Header header,Sequence sequence,
    std::span<const std::uint8_t> plaintext,std::span<std::uint8_t> raw) noexcept
{
    if (!valid(direction) || !valid(header.type) || header.type==Type::init1 || header.has(Flag::unencrypted) ||
        header.packet_id!=sequence.id) return std::nullopt;
    const auto overhead=mac_size+header_size(direction);
    const auto limit=header.type==Type::voice_whisper?receive_buffer_limit:normal_outgoing_limit;
    if (plaintext.size()>limit-overhead || raw.size()<overhead+plaintext.size()||
        byte_spans_overlap(plaintext,raw.first(overhead+plaintext.size())))
        return std::nullopt;
    KeyNonce key;
    if (!material.derive(direction,header.type,sequence,key)) return std::nullopt;
    const auto associated=raw.subspan(mac_size,header_size(direction));
    if (!encode_header(direction,header,associated)) return std::nullopt;
    Tag tag{};
    if (!eax_seal(key,associated,plaintext,raw.subspan(overhead,plaintext.size()),tag)) {
        OPENSSL_cleanse(raw.data(),overhead+plaintext.size());
        return std::nullopt;
    }
    std::copy(tag.begin(),tag.end(),raw.begin());
    return overhead+plaintext.size();
}
std::optional<OpenedPacket> open_encrypted_packet(
    const CryptoMaterial& material,Direction direction,std::uint32_t generation,
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> plaintext) noexcept
{
    const auto packet=parse_datagram(direction,raw);
    if (!packet || packet->header.type==Type::init1 || packet->header.has(Flag::unencrypted) ||
        plaintext.size()<packet->payload.size()||
        byte_spans_overlap(raw,plaintext.first(packet->payload.size()))) return std::nullopt;
    KeyNonce key;
    if (!material.derive(direction,packet->header.type,{packet->header.packet_id,generation},key))
        return std::nullopt;
    Tag tag{};
    std::copy(packet->mac.begin(),packet->mac.end(),tag.begin());
    if (!eax_open(key,packet->associated_header,packet->payload,tag,plaintext)) return std::nullopt;
    return OpenedPacket{packet->header,generation,packet->payload.size()};
}
namespace {
bool bootstrap_direction(Direction direction) noexcept
{
    return direction==Direction::client_to_server||direction==Direction::server_to_client;
}
bool bootstrap_type(Type type) noexcept
{
    // Commands and normal ACKs are the encrypted bootstrap traffic.
    // Other legacy packet types require explicit evidence before widening.
    return type==Type::command||type==Type::command_low||type==Type::ack;
}
void bootstrap_material(KeyNonce& material) noexcept
{
    constexpr char fixed[]="c:\\windows\\system\\firewall32.cpl";
    static_assert(sizeof(fixed)==33);
    std::copy_n(fixed,16,material.key.begin());
    std::copy_n(fixed+16,16,material.nonce.begin());
}
}
std::optional<std::size_t> seal_bootstrap_packet(Direction direction,Header header,
    std::span<const std::uint8_t> plaintext,std::span<std::uint8_t> raw) noexcept
{
    if(!bootstrap_direction(direction)||!bootstrap_type(header.type)||header.has(Flag::unencrypted))
        return std::nullopt;
    const auto overhead=mac_size+header_size(direction);
    if(plaintext.size()>normal_outgoing_limit-overhead||raw.size()<overhead+plaintext.size()||
        byte_spans_overlap(plaintext,raw.first(overhead+plaintext.size())))
        return std::nullopt;
    const auto associated=raw.subspan(mac_size,header_size(direction));
    if(!encode_header(direction,header,associated))return std::nullopt;
    KeyNonce key;bootstrap_material(key);
    Tag tag{};
    if(!eax_seal(key,associated,plaintext,raw.subspan(overhead,plaintext.size()),tag)){
        OPENSSL_cleanse(raw.data(),overhead+plaintext.size());
        return std::nullopt;
    }
    std::copy(tag.begin(),tag.end(),raw.begin());
    return overhead+plaintext.size();
}
std::optional<UntrustedHandshakePacket> open_bootstrap_packet(Direction direction,
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> plaintext) noexcept
{
    if(!bootstrap_direction(direction))return std::nullopt;
    const auto packet=parse_datagram(direction,raw);
    if(!packet||!bootstrap_type(packet->header.type)||packet->header.has(Flag::unencrypted)||
        plaintext.size()<packet->payload.size()||
        byte_spans_overlap(raw,plaintext.first(packet->payload.size())))return std::nullopt;
    KeyNonce key;bootstrap_material(key);
    Tag tag{};std::copy(packet->mac.begin(),packet->mac.end(),tag.begin());
    if(!eax_open(key,packet->associated_header,packet->payload,tag,plaintext))return std::nullopt;
    return UntrustedHandshakePacket{packet->header,packet->payload.size()};
}
bool match_early_bootstrap_ack(std::span<const std::uint8_t> raw,
    std::uint16_t expected_acknowledged_id) noexcept
{
    // Restrict the legacy fallback to the outstanding early clientek (ID 1).
    // No implicit fallback, no generation rollover and no command dispatch.
    if(expected_acknowledged_id!=1)return false;
    const auto packet=parse_datagram(Direction::server_to_client,raw);
    if(!packet||packet->header.type!=Type::ack||packet->header.packet_id>2||
        packet->header.flags!=0||packet->payload.size()!=2)return false;
    std::array<std::uint8_t,2> plaintext{};
    const auto opened=open_bootstrap_packet(Direction::server_to_client,raw,plaintext);
    return opened&&read_be16(plaintext.data())==expected_acknowledged_id;
}
namespace {
constexpr Tag init1_prefix{'T','S','3','I','N','I','T','1'};
bool plain_type(Type type) noexcept
{
    return type==Type::voice||type==Type::voice_whisper||type==Type::ping||
        type==Type::pong||type==Type::ack_low;
}
std::optional<std::size_t> seal_prefix(const Tag& prefix,Direction direction,Header header,
    std::span<const std::uint8_t> payload,std::span<std::uint8_t> raw) noexcept
{
    if(!bootstrap_direction(direction))return std::nullopt;
    const auto overhead=mac_size+header_size(direction);
    const auto limit=header.type==Type::voice_whisper?receive_buffer_limit:normal_outgoing_limit;
    if(payload.size()>limit-overhead||raw.size()<overhead+payload.size()||
        byte_spans_overlap(payload,raw.first(overhead+payload.size())))return std::nullopt;
    if(!encode_header(direction,header,raw.subspan(mac_size,header_size(direction))))return std::nullopt;
    std::copy(prefix.begin(),prefix.end(),raw.begin());
    if(!payload.empty())std::copy(payload.begin(),payload.end(),raw.begin()+overhead);
    return overhead+payload.size();
}
bool prefix_matches(const DatagramView& packet,const Tag& prefix) noexcept
{
    return CRYPTO_memcmp(packet.mac.data(),prefix.data(),prefix.size())==0;
}
}
std::optional<std::size_t> seal_init1_packet(Direction direction,Header header,
    std::span<const std::uint8_t> payload,std::span<std::uint8_t> raw) noexcept
{
    if(header.type!=Type::init1||header.packet_id!=101||!header.has(Flag::unencrypted))
        return std::nullopt;
    return seal_prefix(init1_prefix,direction,header,payload,raw);
}
std::optional<DatagramView> open_init1_packet(Direction direction,
    std::span<const std::uint8_t> raw) noexcept
{
    if(!bootstrap_direction(direction))return std::nullopt;
    const auto packet=parse_datagram(direction,raw);
    // Managed FakeDecrypt selects Init1 by type regardless of flags. The
    // state machine, not this prefix check, must validate ID and payload.
    if(!packet||packet->header.type!=Type::init1||!prefix_matches(*packet,init1_prefix))
        return std::nullopt;
    return packet;
}
std::optional<std::size_t> seal_plain_packet(const CryptoMaterial& material,
    Direction direction,Header header,std::span<const std::uint8_t> payload,
    std::span<std::uint8_t> raw) noexcept
{
    if(!plain_type(header.type)||!header.has(Flag::unencrypted))return std::nullopt;
    Tag prefix{};
    if(!material.signature(prefix))return std::nullopt;
    return seal_prefix(prefix,direction,header,payload,raw);
}
std::optional<DatagramView> open_plain_packet(const CryptoMaterial& material,
    Direction direction,std::span<const std::uint8_t> raw) noexcept
{
    if(!bootstrap_direction(direction))return std::nullopt;
    const auto packet=parse_datagram(direction,raw);
    if(!packet||!plain_type(packet->header.type)||!packet->header.has(Flag::unencrypted))
        return std::nullopt;
    Tag prefix{};
    if(!material.signature(prefix)||!prefix_matches(*packet,prefix))return std::nullopt;
    return packet;
}
} // namespace mssv::ts
