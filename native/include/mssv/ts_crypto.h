// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CRYPTO_H
#define MSSV_TS_CRYPTO_H
#include "mssv/ts_packet.h"
#include <array>
#include <span>

namespace mssv::ts {
using Block = std::array<std::uint8_t,16>;
using Tag = std::array<std::uint8_t,8>;
struct KeyNonce { Block key{}; Block nonce{}; ~KeyNonce() noexcept; };

// Crypto primitive only: no handshake, identity, replay checks or socket.
// All buffers must be disjoint; on failure output is not usable. EAX
// authenticates ciphertext before any plaintext is written.
[[nodiscard]] bool eax_seal(const KeyNonce& material, std::span<const std::uint8_t> header,
    std::span<const std::uint8_t> plaintext, std::span<std::uint8_t> ciphertext, Tag& tag) noexcept;
[[nodiscard]] bool eax_open(const KeyNonce& material, std::span<const std::uint8_t> header,
    std::span<const std::uint8_t> ciphertext, const Tag& tag,
    std::span<std::uint8_t> plaintext) noexcept;

// Session IV derivation from an already established shared secret. Caller
// must establish and authenticate the peer secret before initialization.
class CryptoMaterial final {
public:
    CryptoMaterial() = default;
    ~CryptoMaterial() noexcept;
    CryptoMaterial(const CryptoMaterial&) = delete;
    CryptoMaterial& operator=(const CryptoMaterial&) = delete;
    void reset() noexcept;
    [[nodiscard]] bool initialize(std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta, std::span<const std::uint8_t> shared) noexcept;
    [[nodiscard]] bool ready() const noexcept { return size_ != 0; }
    [[nodiscard]] bool derive(Direction direction, Type type, Sequence seq, KeyNonce& out) const noexcept;
    [[nodiscard]] bool signature(Tag& out) const noexcept;
private:
    std::array<std::uint8_t,64> iv_{};
    Tag signature_{};
    std::size_t size_ = 0;
};
} // namespace mssv::ts
#endif
