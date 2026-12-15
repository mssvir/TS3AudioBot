// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_LICENSE_H
#define MSSV_TS_LICENSE_H
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace mssv::ts {
inline constexpr std::size_t max_license_size=4096;
inline constexpr std::size_t max_license_blocks=16;
inline constexpr std::uint64_t license_epoch=0x50e22700ULL;
using LicenseKey=std::array<std::uint8_t,32>;
enum class LicenseBlockType : std::uint8_t { intermediate=0, server=2, ephemeral=32 };
struct LicenseBlock {
    LicenseBlockType type{};
    LicenseKey key{};
    LicenseKey hash{}; // first 32 bytes of SHA512, not yet scalar-clamped
    std::uint64_t not_before=0;
    std::uint64_t not_after=0;
    std::uint8_t server_type=0;
    std::size_t issuer_offset=0;
    std::size_t issuer_size=0;
};
struct UnverifiedLicenseChain {
    std::array<LicenseBlock,max_license_blocks> blocks{};
    std::size_t count=0;
};
// Structural parsing only. Offsets refer to caller's original input.
// No point validation, license trust, time-of-use check or key derivation.
// Empty version-1 chain follows managed Parse; activation must validate policy.
// On failure output is cleared. Caller must retain the original signed bytes.
[[nodiscard]] bool parse_license(std::span<const std::uint8_t> data,
    UnverifiedLicenseChain& out) noexcept;
// Verify ECDSA/SHA256 proof over the exact license bytes with the supplied
// P-256 public DER key. This alone does NOT establish server identity/trust.
[[nodiscard]] bool verify_license_proof(std::span<const std::uint8_t> public_der,
    std::span<const std::uint8_t> license,std::span<const std::uint8_t> proof) noexcept;
// Require a P-256 point provisioned independently for this endpoint, not
// a pin learned from the untrusted handshake. Verify the exact signed bytes
// and every block's inclusive validity interval at caller-supplied Unix time.
// No clock acquisition, TOFU, point-chain derivation or session activation.
// Success is only a pinned proof/time gate; the returned chain is still
// unverified with respect to Edwards points and possession of their secret.
// On failure the output is cleared. Caller must enforce a trusted wall clock.
[[nodiscard]] bool verify_pinned_license(std::span<const std::uint8_t,65> pinned_point,
    std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
    std::span<const std::uint8_t> proof,std::uint64_t unix_seconds,
    UnverifiedLicenseChain& out) noexcept;
} // namespace mssv::ts
#endif
