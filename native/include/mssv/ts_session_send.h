// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_SESSION_SEND_H
#define MSSV_TS_SESSION_SEND_H
#include "mssv/ts_crypto.h"
#include "mssv/ts_voice_payload.h"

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
        std::span<const std::uint8_t> shared,std::uint16_t initial_ack_committed=false) noexcept;
    [[nodiscard]] bool ready() const noexcept {return material_.ready();}
    // Input header ID is assigned here. Failure after taking a sequence
    // invalidates the session to avoid gaps or nonce reuse.
    [[nodiscard]] bool stage(Type type,std::uint8_t flags,std::uint16_t client_id,
        std::span<const std::uint8_t> payload) noexcept;
    // Explicit C2S legacy cleartext audio path; never used as a fallback
    // for encrypted commands. Owner must enforce confirmed session and
    // negotiated voice policy. The same counter supplies header and audio ID.
    [[nodiscard]] bool stage_voice(std::uint16_t client_id,VoiceCodec codec,
        std::span<const std::uint8_t> audio) noexcept;
    [[nodiscard]] bool stage_whisper(std::uint16_t client_id,VoiceCodec codec,
        std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept;
    [[nodiscard]] bool stage_group_whisper(std::uint16_t client_id,VoiceCodec codec,
        WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept;
    // Explicit cleartext control packets. Owner enforces active session,
    // endpoint, rate/phase checks and records ping time after send.
    [[nodiscard]] bool stage_ping(std::uint16_t client_id) noexcept;
    [[nodiscard]] bool stage_pong(std::uint16_t client_id,const DatagramView& ping) noexcept;
    [[nodiscard]] bool stage_ack_low(std::uint16_t client_id,std::uint16_t acknowledged_id) noexcept;
    // Check the legacy prefix only, never authenticate cleartext input.
    [[nodiscard]] std::optional<DatagramView> incoming_control(
        std::span<const std::uint8_t> raw) const noexcept
    {
        if(direction_!=Direction::client_to_server)return std::nullopt;
        const auto packet=open_plain_packet(material_,Direction::server_to_client,raw);
        if(!packet||(packet->header.type!=Type::ping&&packet->header.type!=Type::pong))
            return std::nullopt;
        return packet;
    }
    [[nodiscard]] std::optional<StagedPacket> pending() const noexcept;
    [[nodiscard]] bool mark_sent() noexcept;
    // Drop only unsent C2S voice/whisper; its reserved sequence is never reused.
    [[nodiscard]] bool discard_staged_voice() noexcept;
private:
    [[nodiscard]] bool can_stage_voice() const noexcept;
    [[nodiscard]] bool stage_voice_bytes(Type type,std::uint8_t flags,std::uint16_t client_id,
        std::span<std::uint8_t> payload) noexcept;
    [[nodiscard]] bool stage_control(Type type,std::uint16_t client_id,
        std::span<const std::uint8_t> payload) noexcept;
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
