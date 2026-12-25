// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_OWNED_CONNECTION_H
#define MSSV_TS_OWNED_CONNECTION_H
#include "mssv/ts_owned_handshake_step.h"
#include <memory>
#include <sys/socket.h>

namespace mssv::ts {
enum class OwnedConnectionPhase { bootstrap,confirming,connected };
struct OwnedConnectionPlan {
    std::uint64_t attempt=0;
    int fd=-1;
    OwnedConnectionPhase phase=OwnedConnectionPhase::bootstrap;
    bool read_interest=false,write_interest=false,needs_work=false;
    std::optional<InitState::Time> deadline;
    bool normal_command=false,low_command=false;
    std::optional<UdpOwnedPhase> bootstrap_phase;
};
struct OwnedConnectionIo {
    OwnedHandshakeStep step=OwnedHandshakeStep::waiting;
    std::optional<UdpCommandInput> input;
    bool datagram_sent=false;
    std::optional<Header> transmitted_header{};
};

// Optional application receive owner. The kernel-selected endpoint and
// current transport attempt are supplied by OwnedConnection only after
// independent trust, key negotiation and authenticated initserver.
// No callback may retain the borrowed payload or reenter the connection.
class AuthenticatedVoiceObserver {
public:
    virtual ~AuthenticatedVoiceObserver()=default;
    virtual bool begin(std::uint64_t attempt,const sockaddr* peer,socklen_t size,std::uint64_t now)noexcept=0;
    virtual void receive(Sequence outer,const IncomingVoiceView&,std::span<const std::uint8_t>,std::uint64_t now)noexcept=0;
    virtual void close()noexcept=0;
};

struct ServerKeyVerifier {
    bool (*accept)(void*,const PublicPoint&) noexcept;
    void* context;
};

// Single-connection owner. The identity and optional verifier context
// outlive the connection. The explicit pin and clientinit are copied. All operations
// are serialized; one captured transport attempt identifies callbacks
// even after transition to the internal authenticated session epoch.
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class OwnedConnection final {
public:
    using Time=InitState::Time;
    explicit OwnedConnection(const Identity& identity,const PublicPoint& pin,
        std::span<char> response_storage,bool keepalive=false) noexcept
        :identity_(identity),pin_(pin),driver_(response_storage,keepalive){}
    explicit OwnedConnection(const Identity& identity,std::span<char> response_storage,
        ServerKeyVerifier verifier,bool keepalive=false) noexcept
        :identity_(identity),verifier_(verifier),driver_(response_storage,keepalive){}
    ~OwnedConnection() noexcept {retire_voice();clear_clientinit();}
    OwnedConnection(const OwnedConnection&)=delete;
    OwnedConnection& operator=(const OwnedConnection&)=delete;
    // Optional diagnostics, bound only before transport admission. Recorder
    // must outlive the connection and remain owner-serialized.
    [[nodiscard]] bool set_network_stats(NetworkStats* stats)noexcept{return driver_.set_network_stats(stats);}
    [[nodiscard]] std::uint64_t attempt() const noexcept {return driver_.attempt();}
    [[nodiscard]] bool ready() const noexcept {return driver_.ready();}
    [[nodiscard]] BootstrapDiagnostic bootstrap_diagnostic() const noexcept {return driver_.bootstrap_diagnostic();}
    // The owner must explicitly opt in, normally at confirmation before
    // voice traffic. No cleartext fallback or implicit sender consent.
    [[nodiscard]] bool attach_authenticated_voice(std::uint64_t id,Time now,
        std::shared_ptr<AuthenticatedVoiceObserver> observer)noexcept
    {
        retire_voice_if_stale();
        auto ms=ticks(now);
        if(voice_||!observer||!id||id!=attempt()||!ready()||!ms)return false;
        sockaddr_storage peer{};socklen_t size=sizeof(peer);
        if(getpeername(driver_.fd(),reinterpret_cast<sockaddr*>(&peer),&size)!=0)return false;
        if(!observer->begin(id,reinterpret_cast<const sockaddr*>(&peer),size,*ms))return false;
        voice_attempt_=id;voice_=std::move(observer);return true;
    }
    [[nodiscard]] bool detach_authenticated_voice(std::uint64_t id)noexcept{
        if(!id||!voice_||id!=voice_attempt_)return false;
        retire_voice();return true;
    }

    [[nodiscard]] std::optional<std::uint64_t> start(const sockaddr* endpoint,socklen_t length,
        ClientHandshakeMode mode,std::uint32_t timestamp,Time now,Time deadline,
        std::string_view clientinit) noexcept
    {
        if(attempt()||!identity_.ready()||(!verifier_.accept&&pin_[0]!=4)||now<Time{}||deadline<=now||
            !ticks(now)||!ticks(deadline)||*ticks(deadline)<=*ticks(now)||
            clientinit.empty()||clientinit.size()>clientinit_.size())return std::nullopt;
        ParsedCommandText parsed{};
        if(!parse_command_text(clientinit,CommandTextKind::named,parsed)||parsed.name!="clientinit"||
            parsed.row_count!=1||parsed.option_count)return std::nullopt;
        retire_voice();
        if(driver_.open(endpoint,length)!=0)return std::nullopt;
        session_epoch_=0;clear_clientinit();
        const auto id=attempt();
        if(!driver_.begin_owned_init(id,mode,timestamp,now,deadline)){
            (void)driver_.close_bootstrap(id);return std::nullopt;
        }
        std::copy(clientinit.begin(),clientinit.end(),clientinit_.begin());
        clientinit_size_=clientinit.size();return id;
    }
    [[nodiscard]] std::optional<OwnedConnectionPlan> plan(std::uint64_t id,Time now) const noexcept
    {
        if(!id||id!=attempt())return std::nullopt;
        OwnedConnectionPlan out{};out.attempt=id;out.fd=driver_.fd();
        if(!session_epoch_){
            const auto p=driver_.owned_bootstrap_plan(id,now);
            if(!p)return std::nullopt;
            using P=UdpOwnedPhase;
            out.bootstrap_phase=p->phase;
            out.read_interest=p->read_interest;out.write_interest=p->write_interest;
            out.needs_work=p->phase==P::solve||p->phase==P::identity_reply||
                p->phase==P::finish_init||p->phase==P::prepare_keys||p->phase==P::activate;
            out.deadline=p->deadline;return out;
        }
        out.phase=ready()?OwnedConnectionPhase::connected:OwnedConnectionPhase::confirming;
        const auto ms=ticks(now);
        if(!ms){out.deadline=now;return out;}
        const auto p=driver_.schedule(session_epoch_,*ms);
        if(!p)return std::nullopt;
        out.read_interest=driver_.read_interest(session_epoch_);out.write_interest=p->write_interest;
        if(p->deadline_ms)out.deadline=time(*p->deadline_ms);
        out.normal_command=driver_.command_actionable(session_epoch_,Type::command);
        out.low_command=driver_.command_actionable(session_epoch_,Type::command_low);
        return out;
    }
    [[nodiscard]] OwnedConnectionIo service_io(std::uint64_t id,Time now,
        bool readable,bool writable,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,
        IncomingVoiceSink voice={}) noexcept
    {
        VoiceRetirementGuard guard{*this};
        using R=OwnedHandshakeStep;using I=UdpCommandInput;
        if(!id||id!=attempt())return {R::stale,{}};
        if(!session_epoch_){
            const auto result=service_owned_handshake_io(driver_,id,now,readable,writable,raw,scratch);
            if(result==R::failed)clear_clientinit();
            return {result,{}};
        }
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return {R::failed,{}};}
        if(!driver_.check_session_time(session_epoch_,*ms))return {R::failed,{}};
        const auto p=driver_.schedule(session_epoch_,*ms);
        if(!p){(void)stop(id);return {R::failed,{}};}
        // Service hard sender/queue deadlines even without POLLOUT.
        // On ordinary events the ready send path has priority over reads.
        if((writable&&p->write_interest)||(p->deadline_ms&&*ms>=*p->deadline_ms)){
            std::optional<Header> transmitted;
            const auto sent=driver_.poll_send(session_epoch_,*ms,&transmitted);
            if(sent==ReliablePoll::failed)return {R::failed,{}};
            const bool accepted=sent==ReliablePoll::sent;
            return {accepted?R::progress:R::waiting,{},accepted,transmitted};
        }
        if(!readable||!driver_.read_interest(session_epoch_))return {R::waiting,{}};
        // Registered owner takes precedence over a temporary diagnostic
        // observer; one delivery path, never duplicate decoding.
        struct Delivery {
            AuthenticatedVoiceObserver* observer;
            std::uint64_t now;
            static void invoke(void* opaque,Sequence seq,const IncomingVoiceView& view,
                std::span<const std::uint8_t> payload)noexcept{
                auto& d=*static_cast<Delivery*>(opaque);
                d.observer->receive(seq,view,payload,d.now);
            }
        } delivery{voice_.get(),*ms};
        if(voice_&&voice_attempt_==id){
            voice={};voice.context=&delivery;voice.authenticated=&Delivery::invoke;
        }
        const auto input=driver_.receive_one(session_epoch_,*ms,raw,scratch,voice);
        switch(input){
        case I::failed:return {R::failed,input};
        case I::stale:return {R::stale,input};
        case I::invalid:return {R::invalid,input};
        case I::would_block:return {R::waiting,input};
        default:return {R::progress,input};
        }
    }
    [[nodiscard]] OwnedHandshakeStep service_work(std::uint64_t id,Time now,
        std::uint64_t unix_seconds,std::size_t puzzle_budget,std::stop_token stop_token={}) noexcept
    {
        using R=OwnedHandshakeStep;
        if(!id||id!=attempt())return R::stale;
        if(session_epoch_)return R::invalid;
        auto pin=pin_;
        if(verifier_.accept&&!stop_token.stop_requested()){
            const auto plan=driver_.owned_bootstrap_plan(id,now);
            if(plan&&plan->phase==UdpOwnedPhase::prepare_keys&&
                (!driver_.offered_public_point(id,pin)||!verifier_.accept(verifier_.context,pin))){
                (void)stop(id);
                return R::failed;
            }
        }
        const auto result=service_owned_handshake_work(driver_,id,now,identity_,pin,unix_seconds,
            std::string_view(clientinit_.data(),clientinit_size_),puzzle_budget,stop_token);
        if(result==R::activated){session_epoch_=driver_.epoch();clear_clientinit();}
        else if(result==R::failed)clear_clientinit();
        return result;
    }
    [[nodiscard]] CommandSessionMessage take(std::uint64_t id,Time now,Type lane,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return {};
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return {SessionGateOutput::failed,0,{}};}
        return driver_.take(session_epoch_,*ms,lane,assembled,text);
    }
    // Call at a serialized track boundary before staging the next source.
    // The attempt guard does not replace the owner's track-generation guard.
    [[nodiscard]] bool discard_staged_voice(std::uint64_t id,Time now) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return false;
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return false;}
        return driver_.discard_staged_voice(session_epoch_,*ms);
    }
    [[nodiscard]] VoiceStageStatus stage_voice(std::uint64_t id,Time now,
        VoiceCodec codec,std::span<const std::uint8_t> audio) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return VoiceStageStatus::not_ready;
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return VoiceStageStatus::failed;}
        return driver_.stage_voice(session_epoch_,*ms,codec,audio);
    }
    [[nodiscard]] VoiceStageStatus stage_whisper(std::uint64_t id,Time now,
        VoiceCodec codec,std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return VoiceStageStatus::not_ready;
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return VoiceStageStatus::failed;}
        return driver_.stage_whisper(session_epoch_,*ms,codec,channels,clients,audio);
    }
    [[nodiscard]] VoiceStageStatus stage_group_whisper(std::uint64_t id,Time now,
        VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return VoiceStageStatus::not_ready;
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return VoiceStageStatus::failed;}
        return driver_.stage_group_whisper(session_epoch_,*ms,codec,type,target,target_id,audio);
    }
    [[nodiscard]] TrackedSendResult request(std::uint64_t id,Time now,std::string_view command,
        std::span<const CommandField> fields,std::uint64_t token,std::uint64_t timeout,
        std::span<char> scratch) noexcept
    {
        VoiceRetirementGuard guard{*this};
        if(!id||id!=attempt()||!session_epoch_)return {TrackedSendStatus::not_ready,{}};
        const auto ms=ticks(now);
        if(!ms){(void)stop(id);return {TrackedSendStatus::not_ready,{}};}
        return driver_.request(session_epoch_,*ms,command,fields,token,timeout,scratch);
    }
    // Consume abandoned application work before starting a replacement.
    [[nodiscard]] bool has_abandoned() const noexcept {return driver_.has_abandoned();}
    [[nodiscard]] std::optional<CommandRequest> take_abandoned() noexcept
    {return driver_.take_abandoned();}
    [[nodiscard]] bool stop(std::uint64_t id) noexcept
    {
        if(!id||id!=attempt())return false;
        const bool closed=session_epoch_?driver_.close(session_epoch_):driver_.close_bootstrap(id);
        if(closed){retire_voice();session_epoch_=0;clear_clientinit();}
        else retire_voice_if_stale();
        return closed;
    }
private:
    void retire_voice()noexcept{
        if(voice_){auto observer=std::move(voice_);voice_attempt_=0;observer->close();}
    }
    void retire_voice_if_stale()noexcept{
        if(voice_&&(!ready()||voice_attempt_!=attempt()))retire_voice();
    }
    struct VoiceRetirementGuard {
        OwnedConnection& owner;
        ~VoiceRetirementGuard(){owner.retire_voice_if_stale();}
    };
    static std::optional<std::uint64_t> ticks(Time now) noexcept
    {
        if(now<Time{})return std::nullopt;
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
    }
    static Time time(std::uint64_t ms) noexcept
    {
        using Ms=std::chrono::milliseconds;
        const auto max=ticks(Time::max()).value_or(0);
        if(ms>max)return Time::max();
        return Time{std::chrono::duration_cast<Time::duration>(Ms{static_cast<Ms::rep>(ms)})};
    }
    void clear_clientinit() noexcept
    {OPENSSL_cleanse(clientinit_.data(),clientinit_.size());clientinit_size_=0;}
    const Identity& identity_;
    const PublicPoint pin_{};
    const ServerKeyVerifier verifier_{};
    UdpCommandDriver<SendCapacity,AckCapacity> driver_;
    std::array<char,normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> clientinit_{};
    std::size_t clientinit_size_=0;
    std::uint64_t session_epoch_=0;
    std::uint64_t voice_attempt_=0;
    std::shared_ptr<AuthenticatedVoiceObserver> voice_;
};
} // namespace mssv::ts
#endif
