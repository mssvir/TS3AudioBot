// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_COMMAND_SESSION_H
#define MSSV_TS_CLIENT_COMMAND_SESSION_H
#include "mssv/ts_ack_queue.h"
#include "mssv/ts_ack_receive.h"
#include "mssv/ts_tracked_send.h"

namespace mssv::ts {
enum class CommandSessionInput { ignored,admitted,duplicate,control,bootstrap_ack,failed,stale,voice };
struct CommandSessionMessage {
    SessionGateOutput status=SessionGateOutput::invalid;
    std::size_t size=0;
    std::optional<ResponseResult> response;
    SessionCommandIssue issue=SessionCommandIssue::none;
    CommandLexicalDiagnostic lexical{};
};
// Serialized post-key command owner. One key/epoch binds the sender,
// receiver, outgoing ACK queue and exclusive tracked-response lane.
// The caller MUST establish independent peer trust, negotiate fresh keys,
// retain the same connected endpoint throughout, and (modern mode) have
// actually sent clientek using the bootstrap path before begin_trusted.
// No DNS, initial handshake or implicit fallback. Inbound voice is opt-in. Legacy cleartext
// keepalive is explicitly opt-in and never renews authenticated idle.
// All scratch spans are disjoint; callbacks may not retain/reenter.
// On failure the owner clears protocol state; caller must close transport
// and consume any abandoned request before starting a fresh connection.
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class ClientCommandSession final {
public:
    explicit ClientCommandSession(std::span<char> body_storage,bool keepalive=false) noexcept
        :response_(body_storage),keepalive_(keepalive){}
    ClientCommandSession(const ClientCommandSession&)=delete;
    ClientCommandSession& operator=(const ClientCommandSession&)=delete;
    [[nodiscard]] bool active() const noexcept {return active_;}
    // Leave queued transition ACKs and initserver on the socket until
    // encrypted clientinit has actually been accepted by the transport.
    [[nodiscard]] bool read_interest() const noexcept {return active_&&!init_pending_;}
    [[nodiscard]] bool command_actionable(Type lane) const noexcept
    {return read_interest()&&gate_.command_actionable(lane);}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return gate_.epoch();}
    [[nodiscard]] bool ready() const noexcept {return active_&&gate_.application_ready();}
    [[nodiscard]] std::uint16_t client_id() const noexcept {return gate_.client_id();}
    [[nodiscard]] std::size_t outstanding() const noexcept {return sender_.outstanding();}
    [[nodiscard]] std::size_t queued_acks() const noexcept {return acks_.size();}
    [[nodiscard]] bool has_abandoned() const noexcept {return abandoned_.has_value();}
    [[nodiscard]] std::optional<CommandRequest> take_abandoned() noexcept
    {const auto request=abandoned_;abandoned_.reset();return request;}
    [[nodiscard]] std::optional<UnauthenticatedPingRtt> take_ping_rtt(std::uint64_t id) noexcept
    {
        if(!ready()||id!=epoch())return std::nullopt;
        const auto result=ping_rtt_;ping_rtt_.reset();return result;
    }
    // clientinit must be a prebuilt canonical single-packet command.
    // Preparation failure never leaves an active partially keyed session.
    [[nodiscard]] std::optional<std::uint64_t> begin_trusted(ClientHandshakeMode mode,
        std::uint64_t now,std::uint64_t deadline,std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared,
        std::string_view clientinit,std::uint16_t initial_ack_committed=false,
        bool allow_early_clientek_ack=false) noexcept
    {
        constexpr auto cap=normal_outgoing_limit-mac_size-header_size(Direction::client_to_server);
        if((allow_early_clientek_ack&&mode!=ClientHandshakeMode::modern)||
            active_||abandoned_||now<last_now_||clientinit.size()>cap||
            now>std::numeric_limits<std::uint64_t>::max()-ConnectionClock::idle_timeout_ms||
            (keepalive_&&now>std::numeric_limits<std::uint64_t>::max()/1000))
            return std::nullopt;
        ParsedCommandText parsed{};
        if(!parse_command_text(clientinit,CommandTextKind::named,parsed)||parsed.name!="clientinit"||
            parsed.row_count!=1||parsed.option_count)return std::nullopt;
        const auto id=gate_.begin(mode,now,deadline);
        if(!id)return std::nullopt;
        active_=true;last_now_=now;
        const auto start=mode==ClientHandshakeMode::modern?SendStart::modern_client:SendStart::legacy_client;
        const auto bytes=std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(clientinit.data()),clientinit.size());
        if(!gate_.prepare_trusted(*id,now,alpha,beta,shared,initial_ack_committed)||
            (mode==ClientHandshakeMode::modern&&!gate_.clientek_committed(*id,now))||
            !sender_.initialize(Direction::client_to_server,start,alpha,beta,shared,initial_ack_committed)||
            !acks_.begin(*id,now)||!sender_.stage(static_cast<std::uint8_t>(Flag::new_protocol),0,bytes,now)){
            abort();return std::nullopt;
        }
        init_pending_=true;early_clientek_ack_=allow_early_clientek_ack;return id;
    }
    [[nodiscard]] bool close(std::uint64_t id) noexcept
    {
        if(!active_||id!=epoch())return false;
        abort();return true;
    }
    [[nodiscard]] bool check_time(std::uint64_t id,std::uint64_t now) noexcept
    {return observe(id,now);}
    // A reactor must recompute after each mutation, call poll at timer
    // expiry even without writable readiness, and drain receive output
    // after admitted input. Snapshot does not advance any clock.
    [[nodiscard]] std::optional<CommandIoSchedule> schedule(std::uint64_t id,
        std::uint64_t now) const noexcept
    {
        if(!active_||id!=epoch())return std::nullopt;
        if(now<last_now_||now>std::numeric_limits<std::uint64_t>::max()-ConnectionClock::idle_timeout_ms||
            (keepalive_&&now>std::numeric_limits<std::uint64_t>::max()/1000))
            return CommandIoSchedule{false,now};
        auto out=sender_.schedule(now);
        out.write_interest=out.write_interest||acks_.size()!=0;
        out.include_deadline(acks_.deadline());
        out.include_deadline(response_.deadline());
        out.include_deadline(ready()?clock_.idle_deadline():gate_.handshake_deadline());
        if(keepalive_&&ready()&&!sender_.has_pending()&&!acks_.size()){
            const auto due=clock_.ping_deadline();
            if(due&&now>=*due)out.write_interest=true;
            else out.include_deadline(due);
        }
        return out;
    }
    // One datagram per call. Initial clientinit is committed only after
    // transport acceptance, never on a blocked send. No other sends are
    // admitted before that transition, so the first sent result is init.
    [[nodiscard]] ReliablePoll poll(std::uint64_t id,std::uint64_t now,
        WireSendFunction send,void* context) noexcept
    {
        if(!observe(id,now))return ReliablePoll::failed;
        if(!send){abort();return ReliablePoll::failed;}
        if(!init_pending_&&acks_.stage_next(id,client_id(),sender_,now)==AckStage::failed){
            abort();return ReliablePoll::failed;
        }
        if(keepalive_&&ready()&&!acks_.size()&&!sender_.has_pending()){
            const auto due=clock_.ping_deadline();
            if(due&&now>=*due&&!sender_.stage_ping(client_id(),now)){
                abort();return ReliablePoll::failed;
            }
        }
        const auto result=sender_.poll(now,send,context);
        if(result==ReliablePoll::failed){abort();return result;}
        if(const auto ping=sender_.sent_ping()){
            if(!clock_.ping_sent(now)||!probe_.record_sent(*ping,now*1000)){
                abort();return ReliablePoll::failed;
            }
        }
        if(init_pending_&&result==ReliablePoll::sent){
            init_pending_=false;
            if(!gate_.clientinit_committed(id,now)){abort();return ReliablePoll::failed;}
        }
        return result;
    }
    // Caller passes only datagrams from the bound endpoint. The optional
    // one-shot early bootstrap ACK and cleartext control are distinct from
    // session admission. Only fresh admitted
    // command traffic or a matched fresh EAX ACK refreshes the idle clock.
    [[nodiscard]] CommandSessionInput receive(std::uint64_t id,std::uint64_t now,
        std::span<const std::uint8_t> raw,std::span<std::uint8_t> scratch,
        IncomingVoiceSink voice={}) noexcept
    {
        using R=CommandSessionInput;
        if(!active_||id!=epoch())return R::stale;
        if(!observe(id,now))return R::failed;
        if(init_pending_)return R::ignored;
        const auto view=parse_datagram(Direction::server_to_client,raw);
        if(!view)return R::ignored;
        if(view->header.type==Type::voice||
            (view->header.type==Type::voice_whisper&&voice.authenticated)){
            return voice.enabled()&&gate_.receive_voice(id,now,raw,scratch,voice)?R::voice:R::ignored;
        }
        if(view->header.has(Flag::unencrypted)){
            if(!keepalive_||!ready())return R::ignored;
            const auto control=sender_.incoming_control(raw);
            if(!control)return R::ignored;
            if(control->header.type==Type::pong){
                const auto sample=probe_.observe_pong(*control,now*1000);
                if(!sample)return R::ignored;
                ping_rtt_=sample;return R::control;
            }
            // At most one pong staged per second. Drop on backpressure
            // rather than queue untrusted requests or delay reliable ACKs.
            if(!make_pong_payload(*control)||acks_.size()||sender_.has_pending()||
                (last_pong_&&now-*last_pong_<ConnectionClock::ping_interval_ms))return R::ignored;
            if(!sender_.stage_pong(client_id(),*control,now)){
                if(!sender_.ready()){abort();return R::failed;}
                return R::ignored;
            }
            last_pong_=now;return R::control;
        }
        ReceiveStatus status=ReceiveStatus::rejected;
        bool activity=false;
        if(view->header.type==Type::command||view->header.type==Type::command_low){
            const auto input=gate_.receive(id,now,raw,scratch);
            status=input.status;activity=status==ReceiveStatus::admitted;
            if(input.ack_type&&acks_.enqueue(id,input,now)==AckEnqueue::failed){
                abort();return R::failed;
            }
        }else if(view->header.type==Type::ack){
            const auto ack=receive_command_ack(gate_,sender_,id,now,raw,scratch);
            status=ack.status;activity=ack.matched;
            // A public-key early ACK can be recognized once, only after
            // actual clientek acceptance attested by the transport owner
            // and before authenticated initserver. Never acknowledge
            // clientinit, update replay state or renew authenticated idle.
            if(status==ReceiveStatus::rejected&&early_clientek_ack_&&!ready()&&
                scratch.size()>=2&&!byte_spans_overlap(raw,scratch)&&
                match_early_bootstrap_ack(raw,1)){
                early_clientek_ack_=false;return R::bootstrap_ack;
            }
        }else return R::ignored;
        if(!sender_.ready()||(ready()&&activity&&!clock_.authenticated_input(now))){
            abort();return R::failed;
        }
        if(status==ReceiveStatus::admitted)return R::admitted;
        if(status==ReceiveStatus::authenticated_duplicate)return R::duplicate;
        return R::ignored;
    }
    // Caller selects the negotiated codec and checks channel/voice policy.
    // Success means copied into the sole pending slot, NOT sent on wire.
    // Give queued ACKs and already staged datagrams priority.
    // Owner invokes this synchronously before replacing a track; a stale
    // epoch cannot discard another session's staged audio. Cannot recall
    // datagrams already accepted by the kernel.
    [[nodiscard]] bool discard_staged_voice(std::uint64_t id,std::uint64_t now) noexcept
    {
        if(!ready()||!observe(id,now))return false;
        if(!sender_.discard_staged_voice(now)){abort();return false;}
        return true;
    }
    [[nodiscard]] VoiceStageStatus stage_voice(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,std::span<const std::uint8_t> audio) noexcept
    {
        using R=VoiceStageStatus;
        if(!active_||id!=epoch()||!ready())return R::not_ready;
        if(!observe(id,now))return R::failed;
        if(acks_.size()||sender_.has_pending())return R::busy;
        if(!sender_.stage_voice(client_id(),codec,audio,now)){
            if(!sender_.ready()){abort();return R::failed;}
            return R::rejected;
        }
        return R::staged;
    }
    [[nodiscard]] VoiceStageStatus stage_whisper(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept
    {
        using R=VoiceStageStatus;
        if(!active_||id!=epoch()||!ready())return R::not_ready;
        if(!observe(id,now))return R::failed;
        if(acks_.size()||sender_.has_pending())return R::busy;
        if(!sender_.stage_whisper(client_id(),codec,channels,clients,audio,now)){
            if(!sender_.ready()){abort();return R::failed;}
            return R::rejected;
        }
        return R::staged;
    }
    [[nodiscard]] VoiceStageStatus stage_group_whisper(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept
    {
        using R=VoiceStageStatus;
        if(!active_||id!=epoch()||!ready())return R::not_ready;
        if(!observe(id,now))return R::failed;
        if(acks_.size()||sender_.has_pending())return R::busy;
        if(!sender_.stage_group_whisper(client_id(),codec,type,target,target_id,audio,now)){
            if(!sender_.ready()){abort();return R::failed;}
            return R::rejected;
        }
        return R::staged;
    }
    [[nodiscard]] TrackedSendResult request(std::uint64_t id,std::uint64_t now,
        std::string_view command,std::span<const CommandField> fields,
        std::uint64_t token,std::uint64_t timeout,std::span<char> scratch) noexcept
    {
        if(!observe(id,now)||!ready())return {TrackedSendStatus::not_ready,{}};
        if(acks_.size())return {TrackedSendStatus::busy,{}};
        const auto result=stage_confirmed_request(gate_,id,sender_,response_,command,fields,
            token,now,timeout,scratch);
        if(result.status==TrackedSendStatus::failed){
            abandoned_=result.request;abort();
        }
        return result;
    }
    // Pre-confirmation records and low-lane records remain distinct.
    // Only application normal-lane text is offered to the tracked
    // response lane. Copy any returned borrowed views synchronously.
    [[nodiscard]] CommandSessionMessage take(std::uint64_t id,std::uint64_t now,Type lane,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        if(!observe(id,now))return {SessionGateOutput::failed,0,{}};
        const auto result=gate_.take(id,now,lane,assembled,text);
        if(result.status==SessionGateOutput::failed){abort();return {result.status,0,{},result.issue,result.lexical};}
        if(result.status==SessionGateOutput::confirmed){
            early_clientek_ack_=false;
            if(!clock_.reset(now)){abort();return {SessionGateOutput::failed,0,{}};}
        }
        CommandSessionMessage out{result.status,result.size,{}};
        if(result.status==SessionGateOutput::application&&lane==Type::command){
            const std::string_view wire(reinterpret_cast<const char*>(text.data()),result.size);
            out.response=response_.receive(wire,now);
            const auto kind=out.response->kind;
            if(kind==ResponseInput::desynchronized||kind==ResponseInput::expired||kind==ResponseInput::invalid){
                if(out.response->request)abandoned_=out.response->request;
                abort();return {SessionGateOutput::failed,0,{},SessionCommandIssue::response};
            }
        }
        return out;
    }
private:
    bool observe(std::uint64_t id,std::uint64_t now) noexcept
    {
        if(!active_||id!=epoch())return false;
        if(now<last_now_||(keepalive_&&now>std::numeric_limits<std::uint64_t>::max()/1000)||!gate_.check_time(id,now)){abort();return false;}
        last_now_=now;
        if(ready()){
            const auto decision=clock_.poll(now,false); // authenticated idle remains independent
            if(decision.action==ConnectionClock::Action::timeout||
                decision.action==ConnectionClock::Action::invalid_time){abort();return false;}
        }
        if(const auto expired=response_.expire(now)){abandoned_=expired;abort();return false;}
        return true;
    }
    void abort() noexcept
    {
        (void)gate_.close(epoch());(void)acks_.close(epoch());sender_.reset();
        if(const auto pending=response_.reset_disconnected())abandoned_=pending;
        probe_.reset();ping_rtt_.reset();last_pong_.reset();
        active_=false;init_pending_=false;early_clientek_ack_=false;
    }
    ClientSessionGate gate_;
    ReliableCommandSender<SendCapacity> sender_;
    AckQueue<AckCapacity> acks_;
    CommandResponse response_;
    ConnectionClock clock_;
    std::optional<CommandRequest> abandoned_;
    std::uint64_t last_now_=0;
    PingProbe probe_;
    std::optional<UnauthenticatedPingRtt> ping_rtt_;
    std::optional<std::uint64_t> last_pong_;
    const bool keepalive_;
    bool active_=false,init_pending_=false,early_clientek_ack_=false;
};
} // namespace mssv::ts
#endif
