// Licensed under the Open Software License v. 3.0.
// Linkable, fail-closed surface for builds without the optional backend.
#include "mssv/ts_modern_key.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_pending_keys.h"
#include <openssl/crypto.h>

namespace mssv::ts {
bool modern_key_available() noexcept {return false;}
bool derive_license_key(const UnverifiedLicenseChain&,LicenseKey& out) noexcept
{out.fill(0);return false;}
TemporaryKey::~TemporaryKey() noexcept {reset();}
void TemporaryKey::reset() noexcept
{
    OPENSSL_cleanse(scalar_.data(),scalar_.size());public_.fill(0);ready_=false;
}
bool TemporaryKey::generate() noexcept {reset();return false;}
bool TemporaryKey::import_clamped(std::span<const std::uint8_t,32>) noexcept
{reset();return false;}
bool TemporaryKey::public_key(LicenseKey& out) const noexcept
{out.fill(0);return false;}
bool TemporaryKey::shared_secret(const LicenseKey&,ModernSharedSecret& out) const noexcept
{out.fill(0);return false;}
std::optional<std::size_t> build_clientek_command(const ClientEkProof&,std::span<char>) noexcept
{return std::nullopt;}
bool make_clientek_proof(const TemporaryKey&,const Identity&,
    std::span<const std::uint8_t,54>,ClientEkProof& out) noexcept
{out={};return false;}
namespace {
template<class Pending>
bool unavailable(TemporaryKey& temporary,Pending& pending,ClientEkProof& proof) noexcept
{
    proof={};
    if(!pending.ready())temporary.reset();
    return false;
}
}
bool prepare_modern_session(TemporaryKey& temporary,const Identity&,
    std::span<const std::uint8_t,65>,std::span<const std::uint8_t>,
    std::span<const std::uint8_t>,std::span<const std::uint8_t>,std::uint64_t,
    std::span<const std::uint8_t>,std::span<const std::uint8_t>,
    CryptoMaterial& pending,ClientEkProof& proof) noexcept
{return unavailable(temporary,pending,proof);}
bool prepare_modern_session(TemporaryKey& temporary,const Identity&,
    std::span<const std::uint8_t,65>,std::span<const std::uint8_t>,
    std::span<const std::uint8_t>,std::span<const std::uint8_t>,std::uint64_t,
    std::span<const std::uint8_t>,std::span<const std::uint8_t>,
    PendingSessionKeys& pending,ClientEkProof& proof) noexcept
{return unavailable(temporary,pending,proof);}
} // namespace mssv::ts
