// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_LIFECYCLE_H
#define MSSV_TS_CLIENT_LIFECYCLE_H
#include "mssv/ts_command_error.h"

namespace mssv::ts {
// The fields required for assigning the local client ID and identifying
// the server version. Other initserver fields remain in the lexical view
// for later typed handling. Strings are escaped borrowed views.
struct InitServerView {
    std::uint16_t client_id=0;
    std::optional<std::uint16_t> protocol_version;
    std::optional<std::string_view> server_version,server_platform;
};
[[nodiscard]] inline std::optional<InitServerView> parse_initserver(
    std::string_view wire) noexcept
{
    ParsedCommandText parsed{};
    if(!parse_command_text(wire,CommandTextKind::named,parsed)||parsed.name!="initserver"||
        parsed.row_count!=1||parsed.option_count!=0)return std::nullopt;
    InitServerView result{};
    for(std::size_t i=0;i<parsed.field_count;++i){
        const auto& f=parsed.fields[i];
        if(f.key=="aclid"||f.key=="pv"){
            const auto v=command_detail::decimal_u32(f.value);
            if(!v||*v>std::numeric_limits<std::uint16_t>::max())return std::nullopt;
            if(f.key=="aclid")result.client_id=static_cast<std::uint16_t>(*v);
            else result.protocol_version=static_cast<std::uint16_t>(*v);
        }else if(f.key=="virtualserver_version")result.server_version=f.value;
        else if(f.key=="virtualserver_platform")result.server_platform=f.value;
    }
    if(result.client_id==0)return std::nullopt;
    return result;
}
enum class ClientHandshakeMode { legacy,modern };
enum class ClientPhase {
    disconnected,handshake,keys_pending,clientek_sent,waiting_initserver,connected,disconnecting
};
// Lifecycle bookkeeping only. The serialized connection owner must
// establish peer trust, bind all events to the same endpoint/attempt,
// enforce handshake deadlines, verify EAX and replay admission, and
// actually commit datagrams before calling the respective transitions.
// Pending keys may seal clientinit, but ordinary traffic must wait for
// the authenticated initserver. No downgrade or implicit reconnect.
// Epochs reject stale callbacks; not a cryptographic authenticator.
class ClientLifecycle final {
public:
    [[nodiscard]] ClientPhase phase() const noexcept {return phase_;}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return epoch_;}
    [[nodiscard]] std::uint16_t client_id() const noexcept {return client_id_;}
    [[nodiscard]] bool application_ready() const noexcept {return phase_==ClientPhase::connected;}
    [[nodiscard]] std::optional<std::uint64_t> begin(ClientHandshakeMode mode) noexcept
    {
        if(phase_!=ClientPhase::disconnected||epoch_==std::numeric_limits<std::uint64_t>::max()||
            (mode!=ClientHandshakeMode::legacy&&mode!=ClientHandshakeMode::modern))return std::nullopt;
        ++epoch_;mode_=mode;phase_=ClientPhase::handshake;return epoch_;
    }
    [[nodiscard]] bool trusted_keys_prepared(std::uint64_t epoch) noexcept
    {return advance(epoch,ClientPhase::handshake,ClientPhase::keys_pending);}
    [[nodiscard]] bool clientek_committed(std::uint64_t epoch) noexcept
    {
        return mode_==ClientHandshakeMode::modern&&
            advance(epoch,ClientPhase::keys_pending,ClientPhase::clientek_sent);
    }
    [[nodiscard]] bool clientinit_committed(std::uint64_t epoch) noexcept
    {
        const auto required=mode_==ClientHandshakeMode::modern?
            ClientPhase::clientek_sent:ClientPhase::keys_pending;
        return advance(epoch,required,ClientPhase::waiting_initserver);
    }
    // Only call after successful session-key EAX authentication,
    // replay admission and typed parsing on the active attempt.
    [[nodiscard]] bool authenticated_initserver(std::uint64_t epoch,
        const InitServerView& server) noexcept
    {
        if(server.client_id==0||!advance(epoch,ClientPhase::waiting_initserver,ClientPhase::connected))
            return false;
        client_id_=server.client_id;return true;
    }
    [[nodiscard]] bool disconnect_committed(std::uint64_t epoch) noexcept
    {return advance(epoch,ClientPhase::connected,ClientPhase::disconnecting);}
    // Owner separately clears all key material, sockets, queues and timers.
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(epoch!=epoch_||phase_==ClientPhase::disconnected)return false;
        phase_=ClientPhase::disconnected;client_id_=0;return true;
    }
private:
    bool advance(std::uint64_t epoch,ClientPhase from,ClientPhase to) noexcept
    {
        if(epoch!=epoch_||phase_!=from)return false;
        phase_=to;return true;
    }
    ClientPhase phase_=ClientPhase::disconnected;
    ClientHandshakeMode mode_=ClientHandshakeMode::legacy;
    std::uint64_t epoch_=0;
    std::uint16_t client_id_=0;
};
} // namespace mssv::ts
#endif
