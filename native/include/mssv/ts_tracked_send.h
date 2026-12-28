// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_TRACKED_SEND_H
#define MSSV_TS_TRACKED_SEND_H
#include "mssv/ts_client_session_gate.h"
#include "mssv/ts_command_response.h"
#include "mssv/ts_reliable_send.h"

namespace mssv::ts {
enum class TrackedSendStatus { staged,not_ready,rejected,busy,failed };
struct TrackedSendResult {
    TrackedSendStatus status;
    std::optional<CommandRequest> request;
};
// Bind one normal tracked request to an EXISTING confirmed session's
// reliable sender. Never initialize another sender/counter under the
// same keys: the caller must retain the sender used for clientinit and
// ensure all three objects belong to the same epoch. No fragmentation.
// Mark response waiting on irrevocable transport staging, not ACK;
// timeout after staging requires teardown (the command may still arrive).
// The owner must handle sender poll failure and drain the response lane.
template<std::size_t Capacity>
[[nodiscard]] inline TrackedSendResult stage_confirmed_request(
    const ClientSessionGate& gate,std::uint64_t epoch,
    ReliableCommandSender<Capacity>& sender,CommandResponse& response,
    std::string_view command,std::span<const CommandField> fields,
    std::uint64_t token,std::uint64_t now_ms,std::uint64_t timeout_ms,
    std::span<char> scratch) noexcept
{
    using R=TrackedSendStatus;
    if(epoch!=gate.epoch()||!gate.application_ready()||!sender.ready())
        return {R::not_ready,{}};
    if(response.phase()!=ResponsePhase::idle)return {R::busy,{}};
    constexpr auto capacity=normal_outgoing_limit-mac_size-header_size(Direction::client_to_server);
    const auto request=response.prepare(command,fields,token,now_ms,timeout_ms,
        scratch.first(std::min(scratch.size(),capacity)));
    if(!request)return {R::rejected,{}};
    const std::span<const std::uint8_t> payload(
        reinterpret_cast<const std::uint8_t*>(scratch.data()),request->wire_size);
    if(!sender.stage(static_cast<std::uint8_t>(Flag::new_protocol),gate.client_id(),payload,now_ms)){
        (void)response.cancel_unsent();
        return {sender.ready()?R::busy:R::failed,{}};
    }
    if(!response.mark_admitted()){
        // This is an invariant failure with serialized ownership. Do not
        // send a staged request whose response reservation was lost.
        sender.reset();return {R::failed,request->request};
    }
    return {R::staged,request->request};
}
} // namespace mssv::ts
#endif
