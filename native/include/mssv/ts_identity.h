// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_IDENTITY_H
#define MSSV_TS_IDENTITY_H
#include <array>
#include <cstdint>
#include <span>
#include <optional>
#include <string_view>
#include <stop_token>
#include <openssl/types.h>

namespace mssv::ts {
using PublicPoint = std::array<std::uint8_t,65>;
using SharedSecret = std::array<std::uint8_t,20>;
using PublicKeyDer = std::array<std::uint8_t,80>;
using ClientUid = std::array<char,28>;
struct IdentityOffsets {
    std::uint64_t valid=0;
    std::uint64_t last_checked=0;
};
enum class SecuritySearchStatus { reached, budget_exhausted, cancelled, offset_exhausted, invalid, crypto_error };
struct SecuritySearchResult {
    SecuritySearchStatus status=SecuritySearchStatus::invalid;
    unsigned level=0;
    std::size_t attempts=0;
};

class Identity final {
public:
    Identity() = default;
    ~Identity() noexcept;
    Identity(const Identity&) = delete;
    Identity& operator=(const Identity&) = delete;
    void reset() noexcept;
    [[nodiscard]] bool ready() const noexcept { return key_ != nullptr; }
    [[nodiscard]] bool generate() noexcept;
    // Generate a fresh identity at the managed client's default security level (8).
    [[nodiscard]] bool generate_with_default_security(IdentityOffsets& offsets) noexcept;
    // Unsigned fixed-width big-endian scalar. Caller owns and wipes input.
    [[nodiscard]] bool import_scalar(std::span<const std::uint8_t,32> scalar) noexcept;
    // Strict DER for the TSLib private-only or libtomcrypt combined format.
    // Caller owns and wipes private DER input/output; no filesystem access.
    [[nodiscard]] bool import_private_der(std::span<const std::uint8_t> der) noexcept;
    [[nodiscard]] std::optional<std::size_t> private_der(std::span<std::uint8_t> out) const noexcept;
    [[nodiscard]] static bool parse_public_der(std::span<const std::uint8_t> der,PublicPoint& out) noexcept;
    // Canonical padded base64, caller-owned output without a trailing NUL.
    [[nodiscard]] std::optional<std::size_t> private_base64(std::span<char> out) const noexcept;
    // Combined libtomcrypt public/private DER (max 114 bytes) and base64 (152).
    [[nodiscard]] std::optional<std::size_t> combined_der(std::span<std::uint8_t> out) const noexcept;
    [[nodiscard]] std::optional<std::size_t> combined_base64(std::span<char> out) const noexcept;
    // Inverse of managed official identity import, NOT secret encryption.
    // Max 225 chars including offset and delimiter, without a trailing NUL.
    [[nodiscard]] std::optional<std::size_t> official_identity(std::uint64_t offset,
        std::span<char> out) const noexcept;
    [[nodiscard]] std::optional<std::size_t> public_base64(std::span<char> out) const noexcept;
    // Plain TSLib/private+public base64 or official decimal-offset V obfuscated identity.
    // Failed imports clear the identity and offsets. Protect/wipe caller-owned secrets.
    [[nodiscard]] bool import_identity_string(std::string_view encoded,IdentityOffsets& offsets,
        std::uint64_t valid=0,std::uint64_t last_checked=0) noexcept;
    // Legacy score: SHA1(public base64 + unsigned decimal offset), zero bits
    // counted least-significant-bit first within each byte.
    [[nodiscard]] std::optional<unsigned> security_level(std::uint64_t offset) const noexcept;
    // Serialized owner only, outside the shared event loop. At most 4096
    // candidate hashes (+ one initial score) per call; stop checked each step.
    // last_checked is the next candidate, saturated on uint64 exhaustion.
    // Do not resume after offset_exhausted. Offsets must belong to this key.
    static constexpr std::size_t max_security_attempts=4096;
    [[nodiscard]] SecuritySearchResult improve_security(IdentityOffsets& offsets,
        unsigned target,std::size_t max_attempts,std::stop_token stop={}) const noexcept;
    [[nodiscard]] bool public_point(PublicPoint& out) const noexcept;
    [[nodiscard]] std::optional<std::size_t> public_der(std::span<std::uint8_t> out) const noexcept;
    [[nodiscard]] bool uid(ClientUid& out) const noexcept;
    // Legacy TSLib shared secret = SHA1(32-byte padded affine X of ECDH).
    // This does NOT authenticate the peer.
    [[nodiscard]] bool legacy_shared_secret(const PublicPoint& peer, SharedSecret& out) const noexcept;
    [[nodiscard]] std::optional<std::size_t> sign(std::span<const std::uint8_t> data,
        std::span<std::uint8_t> signature) const noexcept;
    [[nodiscard]] static bool verify(const PublicPoint& peer, std::span<const std::uint8_t> data,
        std::span<const std::uint8_t> signature) noexcept;
private:
    EVP_PKEY* key_ = nullptr;
};
} // namespace mssv::ts
#endif
