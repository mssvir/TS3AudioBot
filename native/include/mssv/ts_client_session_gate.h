// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_SESSION_GATE_H
#define MSSV_TS_CLIENT_SESSION_GATE_H
#include "mssv/ts_client_lifecycle.h"
#include "mssv/ts_command_receive.h"
#include "mssv/ts_notification.h"

namespace mssv::ts {
enum class SessionGateOutput { wait,pre_confirmation,confirmed,application,invalid,failed,ignored };
enum class SessionCommandIssue : std::uint8_t {none,receive_decode,lexical,initserver_fields,initserver_lane,initserver_state,response};
struct SessionGateMessage {
    SessionGateOutput status;
    std::size_t size=0;
    SessionCommandIssue issue=SessionCommandIssue::none;
    CommandLexicalDiagnostic lexical{};
};
// Client receive-side confirmation gate. The handshake owner must
// establish independent peer trust, negotiate fresh key material, bind
// the UDP endpoint and actually send clientek/clientinit before notifying
// this object. A valid session-key EAX initserver on the ordered normal
// lane confirms possession of that key, not independent identity trust.
// No sender or UDP ownership; no implicit downgrade or fallback.
class ClientSessionGate final {
public:
    [[nodiscard]] std::uint64_t epoch() const noexcept {return lifecycle_.epoch();}
    [[nodiscard]] ClientPhase phase() const noexcept {return lifecycle_.phase();}
    [[nodiscard]] std::optional<std::uint64_t> handshake_deadline() const noexcept
    {
        if(phase()==ClientPhase::disconnected||application_ready())return std::nullopt;
        return deadline_;
    }
    [[nodiscard]] std::uint16_t client_id() const noexcept {return lifecycle_.client_id();}
    [[nodiscard]] bool application_ready() const noexcept {return lifecycle_.application_ready();}
    [[nodiscard]] bool command_actionable(Type lane) const noexcept
    {return receive_phase()&&receiver_.command_actionable(lane);}
    [[nodiscard]] std::optional<std::uint64_t> begin(ClientHandshakeMode mode,
        std::uint64_t now,std::uint64_t deadline) noexcept
    {
        if(deadline<=now||now<last_now_)return std::nullopt;
        const auto epoch=lifecycle_.begin(mode);
        if(!epoch)return std::nullopt;
        last_now_=now;deadline_=deadline;return epoch;
    }
    [[nodiscard]] bool prepare_trusted(std::uint64_t epoch,std::uint64_t now,
        std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
        std::span<const std::uint8_t> shared,std::uint16_t initial_ack_committed=false) noexcept
    {
        if(!observe(epoch,now)||phase()!=ClientPhase::handshake)return false;
        if(!receiver_.initialize(alpha,beta,shared,initial_ack_committed)||!lifecycle_.trusted_keys_prepared(epoch)){
            (void)close(epoch);return false;
        }
        return true;
    }
    [[nodiscard]] bool clientek_committed(std::uint64_t epoch,std::uint64_t now) noexcept
    {return observe(epoch,now)&&lifecycle_.clientek_committed(epoch);}
    [[nodiscard]] bool clientinit_committed(std::uint64_t epoch,std::uint64_t now) noexcept
    {return observe(epoch,now)&&lifecycle_.clientinit_committed(epoch);}
    [[nodiscard]] bool check_time(std::uint64_t epoch,std::uint64_t now) noexcept
    {return observe(epoch,now);}
    [[nodiscard]] CommandReceiveInput receive(std::uint64_t epoch,std::uint64_t now,
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
    {
        if(!observe(epoch,now)||!receive_phase())return {};
        return receiver_.receive(raw,scratch);
    }

    [[nodiscard]] bool receive_voice(std::uint64_t epoch,std::uint64_t now,
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,IncomingVoiceSink sink) noexcept
    {
        if(!observe(epoch,now)||!application_ready())return false;
        return receiver_.receive_voice(raw,scratch,sink);
    }

    [[nodiscard]] SessionReceiveResult receive_normal_ack(std::uint64_t epoch,std::uint64_t now,
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
        AuthenticatedAckSink sink,void* context) noexcept
    {
        if(!observe(epoch,now)||!receive_phase())return {};
        return receiver_.receive_normal_ack(raw,scratch,sink,context);
    }
    // A pre-confirmation message is exposed separately for the owner to
    // buffer/bootstrap (e.g. channel enumeration), never application dispatch.
    // The returned text borrows caller storage. Only normal-lane initserver
    // can confirm; duplicate initserver after confirmation is fatal.
    [[nodiscard]] SessionGateMessage take(std::uint64_t epoch,std::uint64_t now,Type lane,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        using R=SessionGateOutput;
        if(!observe(epoch,now)||!receive_phase())return {R::invalid};
        const auto result=receiver_.take(lane,assembled,text);
        if(result.status==CommandReceiveOutput::wait)return {R::wait};
        if(result.status==CommandReceiveOutput::invalid)return {R::invalid};
        if(result.status!=CommandReceiveOutput::ready)return fail(epoch,SessionCommandIssue::receive_decode);
        const std::string_view wire(reinterpret_cast<const char*>(text.data()),result.size);
        ParsedCommandText parsed{};
        CommandLexicalDiagnostic lexical{};
        const auto classified=classify_incoming_command(wire,parsed,&lexical);
        if(classified.kind==IncomingCommandKind::invalid){
            // TeaSpeak can send large permission catalogs before initserver
            // and group catalogs after confirmation. The Native login/playback
            // path has no consumer for these bootstrap catalogs. Commands
            // have already passed EAX, ordering and whole-text limits. A
            // discarded catalog cannot confirm or grant application access.
            const bool group_catalog=lexical.notification==NotificationKind::ServerGroupList||
                lexical.notification==NotificationKind::ChannelGroupList;
            const bool bootstrap_permissions=!application_ready()&&
                lexical.notification==NotificationKind::PermList;
            const bool exceeds_catalog_storage=lexical.issue==CommandTextIssue::field_count||
                lexical.issue==CommandTextIssue::row_count;
            if(exceeds_catalog_storage&&((application_ready()&&group_catalog)||bootstrap_permissions))
                return {R::ignored};
            (void)close(epoch);
            return {R::failed,0,SessionCommandIssue::lexical,lexical};
        }
        if(classified.notification==NotificationKind::InitServer){
            const auto server=parse_initserver(wire);
            if(lane!=Type::command)return fail(epoch,SessionCommandIssue::initserver_lane);
            if(!server)return fail(epoch,SessionCommandIssue::initserver_fields);
            if(!lifecycle_.authenticated_initserver(epoch,*server))
                return fail(epoch,SessionCommandIssue::initserver_state);
            return {R::confirmed,result.size};
        }
        return {application_ready()?R::application:R::pre_confirmation,result.size};
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!lifecycle_.close(epoch))return false;
        receiver_.reset();return true;
    }
private:
    [[nodiscard]] bool receive_phase() const noexcept
    {return phase()==ClientPhase::waiting_initserver||phase()==ClientPhase::connected;}
    [[nodiscard]] bool observe(std::uint64_t epoch,std::uint64_t now) noexcept
    {
        if(epoch!=lifecycle_.epoch()||phase()==ClientPhase::disconnected||now<last_now_)return false;
        last_now_=now;
        if(!application_ready()&&now>=deadline_){(void)close(epoch);return false;}
        return true;
    }
    [[nodiscard]] SessionGateMessage fail(std::uint64_t epoch,SessionCommandIssue issue) noexcept
    {(void)close(epoch);return {SessionGateOutput::failed,0,issue};}
    ClientLifecycle lifecycle_;
    CommandReceiver receiver_;
    std::uint64_t last_now_=0,deadline_=0;
};
} // namespace mssv::ts
#endif
