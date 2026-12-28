// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_ACK_RECEIVE_H
#define MSSV_TS_ACK_RECEIVE_H
#include "mssv/ts_client_session_gate.h"
#include "mssv/ts_reliable_send.h"

namespace mssv::ts {
struct AckReceiveResult {
    ReceiveStatus status=ReceiveStatus::rejected;
    bool matched=false;
};
// Compose a fresh authenticated normal ACK with the existing command
// retransmission queue. No separate receiver or replay window, no
// bootstrap/ACK-low fallback. Owner binds gate and sender to the same
// trusted epoch and endpoint, serializes calls, and closes on sender
// failure. An admitted unknown ACK is not evidence of delivery.
template<std::size_t Capacity>
[[nodiscard]] inline AckReceiveResult receive_command_ack(
    ClientSessionGate& gate,ReliableCommandSender<Capacity>& sender,
    std::uint64_t epoch,std::uint64_t now,std::span<const std::uint8_t> raw,
    std::span<std::uint8_t> scratch) noexcept
{
    if(!sender.ready())return {};
    struct Context {
        ReliableCommandSender<Capacity>& sender;
        std::uint64_t now;
        bool matched=false;
        static void deliver(void* opaque,const OpenedPacket& packet,
            std::span<const std::uint8_t> payload) noexcept
        {
            auto& ctx=*static_cast<Context*>(opaque);
            ctx.matched=ctx.sender.acknowledge_authenticated(packet,payload,ctx.now);
        }
    } context{sender,now};
    const auto result=gate.receive_normal_ack(epoch,now,raw,scratch,Context::deliver,&context);
    return {result.status,context.matched&&result.status==ReceiveStatus::admitted};
}
} // namespace mssv::ts
#endif
