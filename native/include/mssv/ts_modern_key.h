// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_MODERN_KEY_H
#define MSSV_TS_MODERN_KEY_H
#include "mssv/ts_license.h"
#include <optional>

namespace mssv::ts {
using ModernSharedSecret=std::array<std::uint8_t,64>;
// True only when the optional backend is built and its initialization succeeds.
// A false result must never trigger automatic negotiation of a different mode.
[[nodiscard]] bool modern_key_available() noexcept;
// Optional libsodium backend (MSSV_ENABLE_TS_ED25519). Mathematical
// derivation only; a point or successful derivation is NOT proof of trust.
// Reject empty chains, invalid/small/mixed-order/noncanonical points.
// Validate signature, pinned identity and time policy independently.
// Without the optional backend the operations link but fail closed, clear
// their output where applicable and never derive or activate material.
[[nodiscard]] bool derive_license_key(const UnverifiedLicenseChain& chain,
    LicenseKey& out) noexcept;
class TemporaryKey final {
public:
    TemporaryKey()=default;
    ~TemporaryKey() noexcept;
    TemporaryKey(const TemporaryKey&)=delete;
    TemporaryKey& operator=(const TemporaryKey&)=delete;
    void reset() noexcept;
    [[nodiscard]] bool ready() const noexcept {return ready_;}
    [[nodiscard]] bool generate() noexcept;
    // Already clamped raw little-endian scalar, not an Ed25519 signing
    // seed. Primarily for deterministic interoperability tests; wipe input.
    [[nodiscard]] bool import_clamped(std::span<const std::uint8_t,32> scalar) noexcept;
    [[nodiscard]] bool public_key(LicenseKey& out) const noexcept;
    // SHA512 of the standard compressed Edwards point [scalar]peer.
    // No X25519 conversion, signing-seed expansion or peer authentication.
    [[nodiscard]] bool shared_secret(const LicenseKey& peer,ModernSharedSecret& out) const noexcept;
private:
    LicenseKey scalar_{},public_{};
    bool ready_=false;
};
class Identity;
class CryptoMaterial;
class PendingSessionKeys;
struct ClientEkProof {
    LicenseKey public_key{};
    std::array<std::uint8_t,72> proof{};
    std::size_t proof_size=0;
};
// Sign the temporary public point and the exact server beta with the
// identity that was sent during Init1. This does not start a session.
[[nodiscard]] bool make_clientek_proof(const TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,54> beta,ClientEkProof& out) noexcept;
// Encode the raw proof fields as canonical padded base64 and TeamSpeak
// command escapes. Output untouched on rejection, no trailing NUL.
// This is serialization only; no signature validation or packet admission.
[[nodiscard]] std::optional<std::size_t> build_clientek_command(
    const ClientEkProof& client_ek,std::span<char> out) noexcept;
// Prepare, but do NOT activate, modern session material and raw clientek.
// Alpha must belong to this Init1 exchange; beta is exactly 54 bytes.
// The caller provisions the pin independently and supplies trusted time.
// An already-ready output material is never overwritten. Otherwise every
// attempt consumes/resets the temporary key, including on failure. Output
// proof is cleared on failure. Use a fresh key for each handshake attempt.
// Caller must keep pending material isolated until peer key confirmation,
// enforce phase/endpoint/deadline and send the bootstrap clientek exactly
// once (retransmit identical sealed bytes). No legacy fallback on failure.
[[nodiscard]] bool prepare_modern_session(TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    CryptoMaterial& pending,ClientEkProof& client_ek) noexcept;
// Same preparation gate, retaining the inputs in a one-shot handoff
// instead of a standalone derived material. Still requires clientek send
// acceptance and endpoint/attempt binding before session activation.
[[nodiscard]] bool prepare_modern_session(TemporaryKey& temporary,const Identity& identity,
    std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
    std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
    PendingSessionKeys& pending,ClientEkProof& client_ek) noexcept;
} // namespace mssv::ts
#endif
