// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_SESSION_RECEIVE_H
#define MSSV_TS_SESSION_RECEIVE_H
#include "mssv/ts_crypto.h"
#include "mssv/ts_replay_window.h"

namespace mssv::ts {
enum class ReceiveStatus { rejected, admitted, not_admitted, authenticated_duplicate, authenticated_old };
struct SessionReceiveResult {
    ReceiveStatus status=ReceiveStatus::rejected;
    // Metadata only; scratch plaintext has already been cleared.
    std::optional<OpenedPacket> packet{};
};
// Synchronous queue admission, only for fresh EAX-authenticated packets.
// Copy any accepted data before return; false leaves replay state unchanged.
// Must not re-enter this receiver, retain the span, or throw.
using ReceiveAdmission=bool(*)(void*,const OpenedPacket&,std::span<const std::uint8_t>) noexcept;

// One direction of a single authenticated session. The caller must establish
// peer trust, select the candidate generation within the receive policy,
// filter the endpoint and serialize all calls. No dummy/plaintext fallback.
// Does not send ACKs: reliable duplicate/old ACK policy stays with the owner.
class SessionReceiver final {
public:
    SessionReceiver()=default;
    SessionReceiver(const SessionReceiver&)=delete;
    SessionReceiver& operator=(const SessionReceiver&)=delete;
    void reset() noexcept;
    // Only at new session establishment with a distinct negotiated key.
    // Never reinitialize on a received packet or reuse a previous key.
    [[nodiscard]] bool initialize(Direction direction,std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared) noexcept;
    [[nodiscard]] bool ready() const noexcept {return material_.ready();}
    // raw and scratch disjoint; no writes to replay state on authentication
    // failure or admission failure. Authenticated plaintext scratch is wiped.
    [[nodiscard]] SessionReceiveResult receive(std::uint32_t candidate_generation,
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
        ReceiveAdmission admit,void* context) noexcept;
    // Optional bounded generation selection from this lane's admitted
    // high-water mark. Caller still enforces peer/phase and command
    // reorder policy. One EAX attempt; no generation search or fallback.
    [[nodiscard]] SessionReceiveResult receive_bounded(
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
        std::uint16_t forward_limit,std::uint16_t backward_limit,
        ReceiveAdmission admit,void* context) noexcept;
    [[nodiscard]] std::optional<Sequence> highest(Type type) const noexcept;
private:
    Direction direction_=Direction::server_to_client;
    CryptoMaterial material_;
    std::array<AuthenticatedReplayWindow<128>,type_count> lanes_{};
};
} // namespace mssv::ts
#endif
