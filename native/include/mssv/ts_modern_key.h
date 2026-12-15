// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_MODERN_KEY_H
#define MSSV_TS_MODERN_KEY_H
#include "mssv/ts_license.h"

namespace mssv::ts {
using ModernSharedSecret=std::array<std::uint8_t,64>;
// Optional libsodium backend (MSSV_ENABLE_TS_ED25519). Mathematical
// derivation only; a point or successful derivation is NOT proof of trust.
// Reject empty chains, invalid/small/mixed-order/noncanonical points.
// Validate signature, pinned identity and time policy independently.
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
} // namespace mssv::ts
#endif
