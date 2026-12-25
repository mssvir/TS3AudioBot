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
// Written ranges must not overlap input or tag ranges; alias rejection
// precedes writes. On other failures output is not usable. EAX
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
// Session-encrypted packet codec. Init1 and the legacy fake-signature
// path are intentionally excluded: neither provides EAX authentication.
// The caller owns authenticated sequence/replay checks and must never
// seal a different plaintext using the same direction/type/generation/ID.
struct OpenedPacket {
    Header header;
    std::uint32_t generation;
    std::size_t size;
};
[[nodiscard]] std::optional<std::size_t> seal_encrypted_packet(
    const CryptoMaterial& material, Direction direction, Header header,
    Sequence sequence, std::span<const std::uint8_t> plaintext,
    std::span<std::uint8_t> raw) noexcept;
[[nodiscard]] std::optional<OpenedPacket> open_encrypted_packet(
    const CryptoMaterial& material, Direction direction, std::uint32_t generation,
    std::span<const std::uint8_t> raw, std::span<std::uint8_t> plaintext) noexcept;
// The legacy bootstrap EAX key/nonce is PUBLIC and fixed. Successful
// decoding is not peer authentication, confidentiality or replay protection.
// Keep this result distinct from OpenedPacket (session authentication).
struct UntrustedHandshakePacket {
    Header header;
    std::size_t size;
};
// Explicit bootstrap-only operations. Caller must enforce handshake phase,
// expected type/sequence and endpoint; never use as a general session fallback.
// Raw and plaintext buffers must be disjoint.
[[nodiscard]] std::optional<std::size_t> seal_bootstrap_packet(Direction direction,
    Header header,std::span<const std::uint8_t> plaintext,std::span<std::uint8_t> raw) noexcept;
[[nodiscard]] std::optional<UntrustedHandshakePacket> open_bootstrap_packet(Direction direction,
    std::span<const std::uint8_t> raw,std::span<std::uint8_t> plaintext) noexcept;
// Only for the outstanding dummy-encrypted clientek ACK during transition.
// Caller must first try the session codec, explicitly permit this one ACK,
// and consume permission on acceptance. Not authenticated session activity.
[[nodiscard]] bool match_early_bootstrap_ack(std::span<const std::uint8_t> raw,
    std::uint16_t expected_acknowledged_id) noexcept;
// These codecs validate only the legacy fixed prefix, not header or payload
// integrity. Borrowed views are deliberately not OpenedPacket. Caller must
// enforce phase, endpoint, expected type and packet-specific semantics.
[[nodiscard]] std::optional<std::size_t> seal_init1_packet(Direction direction,
    Header header,std::span<const std::uint8_t> payload,std::span<std::uint8_t> raw) noexcept;
[[nodiscard]] std::optional<DatagramView> open_init1_packet(Direction direction,
    std::span<const std::uint8_t> raw) noexcept;
// Post-key-setup legacy cleartext voice/whisper/ping/pong/ACK-low only.
// Never accept unencrypted commands or normal ACKs; pre-key all-zero
// fake signature intentionally not supported. Buffers must be disjoint.
[[nodiscard]] std::optional<std::size_t> seal_plain_packet(const CryptoMaterial& material,
    Direction direction,Header header,std::span<const std::uint8_t> payload,
    std::span<std::uint8_t> raw) noexcept;
[[nodiscard]] std::optional<DatagramView> open_plain_packet(const CryptoMaterial& material,
    Direction direction,std::span<const std::uint8_t> raw) noexcept;
} // namespace mssv::ts
#endif
