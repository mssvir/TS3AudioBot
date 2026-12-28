// Licensed under the Open Software License v. 3.0.
// Managed reference: TSLib/Full/License.cs, TsCrypt.GetSharedSecret2.
#include "mssv/ts_modern_key.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_pending_keys.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_command_text.h"
#include <sodium.h>
#include <algorithm>

namespace mssv::ts {
namespace {
static_assert(crypto_core_ed25519_BYTES==32&&crypto_core_ed25519_SCALARBYTES==32&&
    crypto_core_ed25519_NONREDUCEDSCALARBYTES==64&&crypto_hash_sha512_BYTES==64);
constexpr LicenseKey root{
    0xcd,0x0d,0xe2,0xae,0xd4,0x63,0x45,0x50,0x9a,0x7e,0x3c,0xfd,0x8f,0x68,0xb3,0xdc,
    0x75,0x55,0xb2,0x9d,0xcc,0xec,0x73,0xcd,0x18,0x75,0x0f,0x99,0x38,0x12,0x40,0x8a};
constexpr LicenseKey order_minus_one{
    0xec,0xd3,0xf5,0x5c,0x1a,0x63,0x12,0x58,0xd6,0x9c,0xf7,0xa2,0xde,0xf9,0xde,0x14,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0x10};
constexpr LicenseKey identity{1};
template<std::size_t N> struct Wiped {
    std::array<std::uint8_t,N> bytes{};
    ~Wiped(){sodium_memzero(bytes.data(),bytes.size());}
};
void clamp(LicenseKey& scalar) noexcept
{
    scalar[0]&=248;scalar[31]&=127;scalar[31]|=64;
}
bool clamped(std::span<const std::uint8_t,32> scalar) noexcept
{
    return (scalar[0]&7)==0&&(scalar[31]&0xc0)==0x40;
}
void reduce(std::span<const std::uint8_t,32> scalar,LicenseKey& out) noexcept
{
    Wiped<64> wide;
    std::copy(scalar.begin(),scalar.end(),wide.bytes.begin());
    crypto_core_ed25519_scalar_reduce(out.data(),wide.bytes.data());
}
// Explicit [L-1]P + P == identity check in addition to the library point
// validator. Older libsodium versions accepted some mixed-order points.
bool valid_point(const LicenseKey& p) noexcept
{
    LicenseKey t{},sum{};
    return crypto_core_ed25519_is_valid_point(p.data())==1&&
        crypto_scalarmult_ed25519_noclamp(t.data(),order_minus_one.data(),p.data())==0&&
        crypto_core_ed25519_add(sum.data(),t.data(),p.data())==0&&
        sodium_memcmp(sum.data(),identity.data(),identity.size())==0;
}
}
bool modern_key_available() noexcept {return sodium_init()>=0;}
bool derive_license_key(const UnverifiedLicenseChain& chain,LicenseKey& out) noexcept
{
    out.fill(0);
    if(sodium_init()<0||chain.count==0||chain.count>chain.blocks.size()||!valid_point(root))
        return false;
    auto parent=root;
    for(std::size_t i=0;i<chain.count;++i){
        const auto& block=chain.blocks[i];
        if((block.type!=LicenseBlockType::intermediate&&block.type!=LicenseBlockType::server&&
            block.type!=LicenseBlockType::ephemeral)||!valid_point(block.key))return false;
        auto hash=block.hash;clamp(hash);
        LicenseKey reduced{},product{},next{};
        reduce(hash,reduced);
        // Managed negated point decoding followed by a final sign flip
        // is algebraically [clamped hash]block.key + parent.
        if(crypto_scalarmult_ed25519_noclamp(product.data(),reduced.data(),block.key.data())!=0||
            crypto_core_ed25519_add(next.data(),product.data(),parent.data())!=0||!valid_point(next))
            return false;
        parent=next;
    }
    out=parent;return true;
}
TemporaryKey::~TemporaryKey() noexcept {reset();}
void TemporaryKey::reset() noexcept
{
    sodium_memzero(scalar_.data(),scalar_.size());public_.fill(0);ready_=false;
}
bool TemporaryKey::generate() noexcept
{
    reset();
    if(sodium_init()<0)return false;
    Wiped<32> raw;
    randombytes_buf(raw.bytes.data(),raw.bytes.size());clamp(raw.bytes);
    return import_clamped(raw.bytes);
}
bool TemporaryKey::import_clamped(std::span<const std::uint8_t,32> scalar) noexcept
{
    reset();
    if(sodium_init()<0||!clamped(scalar))return false;
    Wiped<32> reduced;
    reduce(scalar,reduced.bytes);
    LicenseKey point{};
    if(crypto_scalarmult_ed25519_base_noclamp(point.data(),reduced.bytes.data())!=0||
        !valid_point(point))return false;
    std::copy(scalar.begin(),scalar.end(),scalar_.begin());
    public_=point;ready_=true;return true;
}
bool TemporaryKey::public_key(LicenseKey& out) const noexcept
{
    out=ready_?public_:LicenseKey{};return ready_;
}
bool TemporaryKey::shared_secret(const LicenseKey& peer,ModernSharedSecret& out) const noexcept
{
    out.fill(0);
    if(!ready_||!valid_point(peer))return false;
    Wiped<32> reduced,point;
    reduce(scalar_,reduced.bytes);
    if(crypto_scalarmult_ed25519_noclamp(point.bytes.data(),reduced.bytes.data(),peer.data())!=0||
        crypto_hash_sha512(out.data(),point.bytes.data(),point.bytes.size())!=0){
        out.fill(0);return false;
    }
    return true;
}
std::optional<std::size_t> build_clientek_command(const ClientEkProof& client_ek,
    std::span<char> out) noexcept
{
    if(client_ek.proof_size==0||client_ek.proof_size>client_ek.proof.size())return std::nullopt;
    // sodium_base64_ENCODED_LEN includes the terminating NUL.
    std::array<char,sodium_base64_ENCODED_LEN(32,sodium_base64_VARIANT_ORIGINAL)> ek{};
    std::array<char,sodium_base64_ENCODED_LEN(72,sodium_base64_VARIANT_ORIGINAL)> proof{};
    if(sodium_init()<0)return std::nullopt;
    if(!sodium_bin2base64(ek.data(),ek.size(),client_ek.public_key.data(),
        client_ek.public_key.size(),sodium_base64_VARIANT_ORIGINAL)||
        !sodium_bin2base64(proof.data(),proof.size(),client_ek.proof.data(),
        client_ek.proof_size,sodium_base64_VARIANT_ORIGINAL))return std::nullopt;
    const std::array<CommandField,2> fields{{{"ek",ek.data()},{"proof",proof.data()}}};
    return build_command_text("clientek",fields,out);
}
bool make_clientek_proof(const TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,54> beta,ClientEkProof& out) noexcept
{
    out={};
    ClientEkProof candidate{};
    if(!temporary.public_key(candidate.public_key))return false;
    std::array<std::uint8_t,86> transcript{};
    std::copy(candidate.public_key.begin(),candidate.public_key.end(),transcript.begin());
    std::copy(beta.begin(),beta.end(),transcript.begin()+32);
    const auto length=identity.sign(transcript,candidate.proof);
    if(!length||*length==0||*length>candidate.proof.size())return false;
    candidate.proof_size=*length;
    out=candidate;
    return true;
}
namespace {
template<class Pending>
bool prepare_modern(TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    Pending& pending,ClientEkProof& client_ek) noexcept
{
    client_ek={};
    if(pending.ready())return false;
    struct ConsumeKey {
        TemporaryKey& key;
        ~ConsumeKey(){key.reset();}
    } consume{temporary};
    if(alpha.size()!=10||beta.size()!=54||!temporary.ready()||!identity.ready())
        return false;
    UnverifiedLicenseChain chain{};
    LicenseKey peer{};
    ClientEkProof candidate{};
    Wiped<64> shared;
    if(!verify_pinned_license(pinned_point,presented_der,license,server_proof,unix_seconds,chain)||
        !derive_license_key(chain,peer)||!temporary.shared_secret(peer,shared.bytes)||
        !make_clientek_proof(temporary,identity,beta.first<54>(),candidate))return false;
    if(!pending.initialize(alpha,beta,shared.bytes))return false;
    client_ek=candidate;
    return true;
}
} // namespace
bool prepare_modern_session(TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    CryptoMaterial& pending,ClientEkProof& client_ek) noexcept
{
    return prepare_modern(temporary,identity,pinned_point,presented_der,license,
        server_proof,unix_seconds,alpha,beta,pending,client_ek);
}
bool prepare_modern_session(TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    PendingSessionKeys& pending,ClientEkProof& client_ek) noexcept
{
    return prepare_modern(temporary,identity,pinned_point,presented_der,license,
        server_proof,unix_seconds,alpha,beta,pending,client_ek);
}
} // namespace mssv::ts
