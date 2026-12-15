// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_SESSION_SEND_H
#define MSSV_TS_SESSION_SEND_H
#include "mssv/ts_crypto.h"

namespace mssv::ts {
// Explicit starting command counter for the negotiated handshake.
// Client legacy skips ID 0, modern also consumes ID 1 for clientek.
enum class SendStart { zero, legacy_client, modern_client };
struct StagedPacket {
    Header header;
    Sequence sequence;
    std::span<const std::uint8_t> wire;
};
// Serialized single direction sender, for a distinct authenticated session.
// At most one sealed pending packet; retry exactly its wire bytes on
// transport backpressure. No implicit dropping, resealing or key fallback.
// Owner must copy reliable wire into retransmission storage and reserve
// queue capacity before transport send; commit only after acceptance.
class SessionSender final {
public:
    SessionSender()=default;
    ~SessionSender() noexcept;
    SessionSender(const SessionSender&)=delete;
    SessionSender& operator=(const SessionSender&)=delete;
    void reset() noexcept;
    [[nodiscard]] bool initialize(Direction direction,SendStart start,
        std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
        std::span<const std::uint8_t> shared) noexcept;
    [[nodiscard]] bool ready() const noexcept {return material_.ready();}
    // Input header ID is assigned here. Failure after taking a sequence
    // invalidates the session to avoid gaps or nonce reuse.
    [[nodiscard]] bool stage(Type type,std::uint8_t flags,std::uint16_t client_id,
        std::span<const std::uint8_t> payload) noexcept;
    [[nodiscard]] std::optional<StagedPacket> pending() const noexcept;
    [[nodiscard]] bool mark_sent() noexcept;
private:
    void clear_pending() noexcept;
    CryptoMaterial material_;
    OutgoingSequences sequences_;
    Direction direction_=Direction::server_to_client;
    Header header_{};
    Sequence sequence_{};
    std::array<std::uint8_t,receive_buffer_limit> wire_{};
    std::size_t size_=0;
};
} // namespace mssv::ts
#endif
