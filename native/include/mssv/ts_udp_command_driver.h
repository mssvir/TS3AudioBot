// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_UDP_COMMAND_DRIVER_H
#define MSSV_TS_UDP_COMMAND_DRIVER_H
#include "mssv/ts_client_command_session.h"
#include "mssv/ts_udp_socket.h"
#include "mssv/ts_network_stats.h"
#include "mssv/ts_init_wire.h"
#include "mssv/ts_pending_keys.h"
#include "mssv/ts_clientek_exchange.h"
#include "mssv/ts_modern_key.h"
#include "mssv/ts_handshake_fields.h"
#include <openssl/rand.h>

namespace mssv::ts {
struct UdpInitInput {
    UdpSocket::State transport;
    InitInput protocol=InitInput::ignored;
    std::optional<std::uint32_t> server_error;
};
enum class UdpNegotiationInput { stale,invalid,would_block,ignored,candidate,duplicate,failed };
enum class UdpCommandInput { would_block,ignored,admitted,duplicate,control,bootstrap_ack,invalid,stale,failed,voice };
enum class UdpOwnedPhase { init1,solve,identity_reply,finish_init,negotiation,
    initial_ack,prepare_keys,clientek,activate,expired };
// Diagnostic metadata only; no packet bytes, field values, keys or identity.
enum class BootstrapIssue : std::uint8_t {
    none, conflicting_fragment, reassembly, trailing_fragment, compression, negotiation_fields
};
struct BootstrapDiagnostic {
    BootstrapIssue issue=BootstrapIssue::none;
    std::uint16_t accepted=0;
};
struct UdpOwnedPlan {
    UdpOwnedPhase phase=UdpOwnedPhase::expired;
    bool read_interest=false,write_interest=false;
    InitState::Time deadline{};
};
// Linux single-owner connected UDP adapter. The same socket is used for
// externally driven initial bootstrap and the post-key command session.
// Kernel endpoint filtering is NOT peer authentication. External owner
// must establish independent trust and fresh keys; optional Init1 wire
// exchange, optional keepalive and opt-in voice delivery; no DNS or reactor.
// No internal polling loop or threads; each I/O call handles one datagram.
// fd() is borrowed solely for readiness registration; never close,
// reconnect, read or write it externally.
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class UdpCommandDriver final {
public:
    explicit UdpCommandDriver(std::span<char> body_storage,bool keepalive=false) noexcept
        :session_(body_storage,keepalive){}
    ~UdpCommandDriver() noexcept {clear_identity_reply();}
    // Optional borrowed recorder; configure only while closed. The owner
    // retains it for this transport lifetime. No allocation when disabled.
    [[nodiscard]] bool set_network_stats(NetworkStats* stats)noexcept{
        if(fd()>=0||session_.active())return false;
        stats_=stats;return true;
    }
    [[nodiscard]] int fd() const noexcept {return socket_.fd();}
    // Transport attempt is distinct from the authenticated session epoch.
    [[nodiscard]] std::uint64_t attempt() const noexcept {return fd()>=0?attempt_:0;}
    [[nodiscard]] bool ready() const noexcept {return session_.ready();}
    [[nodiscard]] BootstrapDiagnostic bootstrap_diagnostic() const noexcept {return bootstrap_diagnostic_;}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return session_.epoch();}
    [[nodiscard]] bool has_abandoned() const noexcept {return session_.has_abandoned();}
    [[nodiscard]] std::optional<CommandRequest> take_abandoned() noexcept
    {return session_.take_abandoned();}
    [[nodiscard]] std::optional<UnauthenticatedPingRtt> take_ping_rtt(std::uint64_t id) noexcept
    {
        if(!matches(id))return {};
        auto sample=session_.take_ping_rtt(id);
        if(sample&&stats_)(void)stats_->add_ping_us(sample->elapsed_us);
        return sample;
    }
    [[nodiscard]] int open(const sockaddr* peer,socklen_t length) noexcept
    {
        if(session_.active())return EALREADY;
        // Recover the old request before allocating a new socket or attempt.
        if(session_.has_abandoned())return EBUSY;
        if(attempt_==std::numeric_limits<std::uint64_t>::max())return EOVERFLOW;
        const int error=socket_.open(peer,length);
        if(!error){if(stats_)stats_->reset();++attempt_;bootstrap_diagnostic_={};init_.reset();clientek_.reset();owned_pending_.reset();clear_identity_reply();init_active_=init_used_=false;clientek_accepted_=false;}
        return error;
    }
    // Unconditional administrative shutdown by the serialized owner.
    // Deferred callbacks must use the attempt-checked overload.
    void close_bootstrap() noexcept
    {if(!session_.active())abort_init();}
    [[nodiscard]] bool close_bootstrap(std::uint64_t attempt_id) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active())return false;
        abort_init();return true;
    }
    using InitTime=InitWireExchange::Time;
    // Opt-in Init1 exchange on this socket. Existing externally driven
    // bootstrap remains available for compatibility. No automatic restart
    // on an unauthenticated request; close and open a fresh endpoint first.
    [[nodiscard]] bool begin_init(std::uint32_t timestamp,std::uint32_t random_word,
        InitTime now,InitTime deadline) noexcept
    {
        if(fd()<0||session_.active()||init_used_||clientek_.active()||clientek_accepted_||owned_pending_.ready())return false;
        if(!init_.begin(timestamp,random_word,now,deadline))return false;
        init_attempt_deadline_=deadline;init_active_=init_used_=true;return true;
    }
    // Preferred entry: select the protocol from independent configuration
    // and generate the step0 random word internally. The caller supplies
    // the Unix timestamp and steady-clock deadline, not peer trust.
    // Keep the managed nonnegative 31-bit wire range.
    [[nodiscard]] bool begin_owned_init(std::uint64_t attempt_id,ClientHandshakeMode mode,
        std::uint32_t timestamp,InitTime now,InitTime deadline) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_used_||
            clientek_.active()||clientek_accepted_||owned_pending_.ready()||
            deadline<=now||(mode!=ClientHandshakeMode::legacy&&mode!=ClientHandshakeMode::modern))
            return false;
        if(mode==ClientHandshakeMode::modern&&!modern_key_available()){
            abort_init();return false;
        }
        std::array<std::uint8_t,4> random{};
        if(RAND_bytes(random.data(),static_cast<int>(random.size()))!=1){
            abort_init();return false;
        }
        const auto word=init_detail::get32(random.data())&0x7fffffffu;
        if(!begin_init(timestamp,word,now,deadline))return false;
        owned_mode_=mode;return true;
    }
    [[nodiscard]] InitPhase init_phase() const noexcept {return init_.phase();}
    // Passive bootstrap plan for the configured owned path, with one
    // steady-clock deadline domain. Recompute after each operation.
    // solve/identity_reply/prepare_keys are explicit owner work, not
    // POLLOUT interest; serialize and do bounded crypto off the reactor.
    // A snapshot does not advance timers or mutate the socket.
    [[nodiscard]] std::optional<UdpOwnedPlan> owned_bootstrap_plan(
        std::uint64_t attempt_id,InitTime now) const noexcept
    {
        using P=UdpOwnedPhase;
        if(!attempt_id||attempt_id!=attempt()||!owned_mode_||session_.active())
            return std::nullopt;
        if(init_active_){
            if(!init_.time_valid(now))return UdpOwnedPlan{P::expired,false,false,now};
            const auto deadline=init_.next_deadline(now);
            if(!deadline)return UdpOwnedPlan{P::expired,false,false,now};
            if(init_.reply_sent())return UdpOwnedPlan{P::finish_init,false,false,init_attempt_deadline_};
            if(init_.phase()==InitPhase::solving)return UdpOwnedPlan{P::solve,false,false,*deadline};
            if(init_.phase()==InitPhase::solution_ready)
                return UdpOwnedPlan{P::identity_reply,false,false,*deadline};
            return UdpOwnedPlan{P::init1,init_.read_interest(),init_.write_interest(now),*deadline};
        }
        const auto count=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        if(count<0||!owned_deadline_ms_)return UdpOwnedPlan{P::expired,false,false,now};
        const auto ms=static_cast<std::uint64_t>(count);
        if(ms<owned_last_ms_||ms>=*owned_deadline_ms_)
            return UdpOwnedPlan{P::expired,false,false,now};
        // Every bootstrap deadline below is bounded by the original
        // steady-clock deadline, whose millisecond conversion was checked.
        const auto time=[](std::uint64_t value){
            using Ms=std::chrono::milliseconds;
            return InitTime{std::chrono::duration_cast<InitTime::duration>(
                Ms{static_cast<Ms::rep>(value)})};
        };
        const auto limit=time(*owned_deadline_ms_);
        if(!initial_candidate_){
            if(!init_.reply_sent()||!init_.time_valid(now))
                return UdpOwnedPlan{P::expired,false,false,now};
            return UdpOwnedPlan{P::negotiation,true,init_.write_interest(now),
                std::min(limit,init_.next_deadline(now).value_or(limit))};
        }
        if(!initial_ack_sent_){
            const auto ack=initial_ack_schedule(attempt_id,ms);
            return ack?UdpOwnedPlan{P::initial_ack,true,ack->write_interest,
                time(ack->deadline_ms.value_or(*owned_deadline_ms_))}:
                UdpOwnedPlan{P::expired,false,false,now};
        }
        if(clientek_.active()){
            const auto ek=clientek_.schedule(attempt_id,ms);
            if(!ek)return UdpOwnedPlan{P::expired,false,false,now};
            const auto due=time(ek->deadline_ms.value_or(*owned_deadline_ms_));
            if(!ek->write_interest&&due<=now)return UdpOwnedPlan{P::expired,false,false,now};
            if(clientek_.accepted()&&clientek_verified_)return UdpOwnedPlan{P::activate,false,false,limit};
            return UdpOwnedPlan{P::clientek,clientek_.accepted(),ek->write_interest,due};
        }
        return UdpOwnedPlan{owned_pending_.ready()?P::activate:P::prepare_keys,false,false,limit};
    }
    // Untagged compatibility methods cannot service an explicitly owned
    // exchange. Reactor callbacks use the captured attempt, not a fresh
    // attempt() lookup when an old event happens to arrive.
    [[nodiscard]] bool init_write_interest(InitTime now) const noexcept
    {return !owned_mode_&&init_write_interest(attempt(),now);}
    [[nodiscard]] bool init_write_interest(std::uint64_t attempt_id,InitTime now) const noexcept
    {return matches_init(attempt_id)&&init_.write_interest(now);}
    [[nodiscard]] std::optional<InitTime> init_deadline(InitTime now) const noexcept
    {return owned_mode_?std::nullopt:init_deadline(attempt(),now);}
    [[nodiscard]] std::optional<InitTime> init_deadline(std::uint64_t attempt_id,InitTime now) const noexcept
    {return matches_init(attempt_id)?init_.next_deadline(now):std::nullopt;}
    // A hard timeout must be serviced even without read/write readiness.
    [[nodiscard]] bool check_init_time(std::uint64_t attempt_id,InitTime now) noexcept
    {
        if(!matches_init(attempt_id))return false;
        if(!init_.check_time(now)){abort_init();return false;}
        return true;
    }
    // One whole datagram. The send and commit occur without intervening
    // owner operations. Retry on writable readiness, not a spin loop.
    [[nodiscard]] ReliablePoll poll_init_send(InitTime now) noexcept
    {return owned_mode_?ReliablePoll::failed:poll_init_send(attempt(),now);}
    [[nodiscard]] ReliablePoll poll_init_send(std::uint64_t attempt_id,InitTime now) noexcept
    {
        if(!check_init_time(attempt_id,now))return ReliablePoll::failed;
        return send_init_datagram(now);
    }
    // A lost step4 datagram must not strand the owned negotiation.
    // Retry the same retained reply, with the original Init1 timer and
    // identity, only until a typed candidate has been admitted.
    [[nodiscard]] ReliablePoll poll_owned_init_retry(std::uint64_t attempt_id,InitTime now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!owned_mode_||init_active_||
            !identity_reply_||initial_candidate_||session_.active()||!init_.reply_sent())
            return ReliablePoll::failed;
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        if(ms<0){abort_init();return ReliablePoll::failed;}
        if(!check_owned_handshake(attempt_id,static_cast<std::uint64_t>(ms)))
            return ReliablePoll::failed;
        if(!init_.check_time(now)){abort_init();return ReliablePoll::failed;}
        return send_init_datagram(now);
    }
    [[nodiscard]] UdpInitInput receive_init_one(InitTime now,
        std::span<std::uint8_t> raw) noexcept
    {
        if(owned_mode_)return {UdpSocket::State::invalid,InitInput::ignored,{}};
        return receive_init_one(attempt(),now,raw);
    }
    [[nodiscard]] UdpInitInput receive_init_one(std::uint64_t attempt_id,InitTime now,
        std::span<std::uint8_t> raw) noexcept
    {
        using S=UdpSocket::State;
        if(!matches_init(attempt_id))return {S::invalid,InitInput::ignored,{}};
        if(!init_.check_time(now)){
            const auto result=init_.phase()==InitPhase::expired?InitInput::expired:InitInput::failed;
            abort_init();return {S::invalid,result,{}};
        }
        // After step4 acceptance the next packet may carry key negotiation.
        // Leave it queued for explicit same-socket handoff.
        if(init_.reply_sent()||(owned_mode_&&!init_.read_interest())||raw.size()<receive_buffer_limit)
            return {S::invalid,InitInput::ignored,{}};
        const auto input=socket_.receive(raw.first(receive_buffer_limit));
        if(input.state==S::failed){abort_init();return {S::failed,InitInput::failed,{}};}
        if(input.state!=S::ok)return {input.state,InitInput::ignored,{}};
        const auto result=init_.receive(raw.first(input.size),now);
        const auto error=init_.error_code();
        if(result!=InitInput::accepted&&result!=InitInput::ignored)abort_init();
        return {S::ok,result,error};
    }
    // Serialized owner only: puzzle work must run away from a shared
    // network reactor. No concurrent calls on this driver.
    [[nodiscard]] ChallengeProgress advance_init(std::size_t budget,InitTime now,
        std::stop_token stop={}) noexcept
    {
        if(owned_mode_)return {ChallengeStatus::invalid,0,0};
        return advance_init(attempt(),budget,now,stop);
    }
    [[nodiscard]] ChallengeProgress advance_init(std::uint64_t attempt_id,
        std::size_t budget,InitTime now,std::stop_token stop={}) noexcept
    {
        if(!matches_init(attempt_id))return {ChallengeStatus::invalid,0,0};
        if(!check_init_time(attempt_id,now))return {ChallengeStatus::cancelled,0,0};
        const auto result=init_.advance(budget,now,stop);
        if(init_.phase()==InitPhase::failed||init_.phase()==InitPhase::expired)abort_init();
        return result;
    }
    [[nodiscard]] bool prepare_init_reply(std::span<const std::uint8_t> command,
        InitTime now) noexcept
    {
        if(!init_active_||owned_mode_)return false;
        if(!init_.check_time(now)){abort_init();return false;}
        return init_.prepare_reply(command,now);
    }
    // Generate the Init1 alpha inside the current transport and serialize
    // the same identity that must subsequently derive/sign the session.
    // No raw alpha accessor. The peer must echo the legacy alpha; modern
    // preparation must use these same inputs. Randomness failure is terminal.
    [[nodiscard]] bool prepare_identity_reply(std::uint64_t attempt_id,
        const Identity& identity,InitTime now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!init_active_||identity_reply_)return false;
        if(!init_.check_time(now)){abort_init();return false;}
        if(init_.phase()!=InitPhase::solution_ready)return false;
        std::array<char,init_client_payload_limit-init_reply_prefix_size> command{};
        if(!identity.public_point(init_identity_)||
            RAND_bytes(init_alpha_.data(),static_cast<int>(init_alpha_.size()))!=1){
            abort_init();return false;
        }
        const auto size=build_clientinitiv_command(identity,init_alpha_,command);
        if(!size||!init_.prepare_reply(
            {reinterpret_cast<const std::uint8_t*>(command.data()),*size},now)){
            abort_init();return false;
        }
        identity_reply_=true;return true;
    }
    // Handoff after actual step4 acceptance. The explicitly owned profile
    // retains the exact reply for retries until typed candidate admission.
    // The identity-owned profile carries the original absolute deadline through
    // key negotiation, clientek and authenticated initserver. All subsequent
    // uint64_t times in that profile are milliseconds since steady_clock epoch.
    // No identity proof or session activation is implied by this handoff.
    [[nodiscard]] bool finish_init(InitTime now) noexcept
    {return !owned_mode_&&finish_init(attempt(),now);}
    [[nodiscard]] bool finish_init(std::uint64_t attempt_id,InitTime now) noexcept
    {
        if(!check_init_time(attempt_id,now))return false;
        if(!init_.reply_sent()||(owned_mode_&&!identity_reply_))return false;
        if(identity_reply_){
            const auto current=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
            const auto limit=std::chrono::duration_cast<std::chrono::milliseconds>(init_attempt_deadline_.time_since_epoch()).count();
            if(current<0||limit<=current){abort_init();return false;}
            owned_last_ms_=static_cast<std::uint64_t>(current);
            owned_deadline_ms_=static_cast<std::uint64_t>(limit);
        }
        if(!owned_mode_)init_.reset();
        init_active_=false;return true;
    }
    // Arm this deadline even when no datagram is readable or writable.
    // Stale attempt callbacks cannot close a new transport.
    [[nodiscard]] std::optional<std::uint64_t> owned_handshake_deadline(std::uint64_t attempt_id) const noexcept
    {return attempt_id&&attempt_id==attempt()&&owned_deadline_ms_?owned_deadline_ms_:std::nullopt;}
    [[nodiscard]] bool check_owned_handshake(std::uint64_t attempt_id,std::uint64_t now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!owned_deadline_ms_)return false;
        if(now<owned_last_ms_||now>=*owned_deadline_ms_){abort_init();return false;}
        owned_last_ms_=now;return true;
    }
    [[nodiscard]] UdpSocket::Result bootstrap_send(std::span<const std::uint8_t> raw) noexcept
    {
        if(session_.active()||init_active_||clientek_.active()||owned_pending_.ready()||identity_reply_)
            return {UdpSocket::State::invalid,0,EBUSY};
        const auto result=socket_.send(raw);
        if(result.state==UdpSocket::State::failed)abort_init();
        return result;
    }
    [[nodiscard]] UdpSocket::Result bootstrap_receive(std::span<std::uint8_t> raw) noexcept
    {
        if(session_.active()||init_active_||owned_mode_)return {UdpSocket::State::invalid,0,EBUSY};
        const auto result=socket_.receive(raw);
        if(result.state==UdpSocket::State::failed)abort_init();
        return result;
    }
    // Explicit attempt and deadline on bootstrap reads in the owned profile.
    // A successful datagram is still untrusted; packet admission is separate.
    [[nodiscard]] UdpSocket::Result receive_owned_bootstrap(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw) noexcept
    {
        using S=UdpSocket::State;
        if(!attempt_id||attempt_id!=attempt()||!owned_mode_||!identity_reply_||
            init_active_||session_.active()||initial_candidate_)return {S::invalid,0,EBUSY};
        if(!check_owned_handshake(attempt_id,now))return {S::failed,0,ETIMEDOUT};
        if(raw.size()<receive_buffer_limit)return {S::invalid,0,EINVAL};
        const auto result=socket_.receive(raw.first(receive_buffer_limit));
        if(result.state==S::failed)abort_init();
        return result;
    }
    // Pre-session diagnostic only. Check an encrypted ACK with the alpha
    // belonging to this attempt without exposing it or activating a session.
    [[nodiscard]] bool matches_observed_clientek_ack(std::uint64_t attempt_id,
        std::span<const std::uint8_t,54> beta,std::span<const std::uint8_t,64> shared,
        std::span<const std::uint8_t> raw) const noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||owned_mode_!=ClientHandshakeMode::modern||
            !identity_reply_||init_active_||session_.active()||initial_candidate_)return false;
        const auto packet=parse_datagram(Direction::server_to_client,raw);
        if(!packet||packet->header.type!=Type::ack||
            (packet->header.flags&~static_cast<unsigned>(Flag::new_protocol))!=0||packet->payload.size()!=2)
            return false;
        CryptoMaterial material;
        if(!material.initialize(init_alpha_,beta,shared))return false;
        std::array<std::uint8_t,2> plaintext{};
        return open_encrypted_packet(material,Direction::server_to_client,0,raw,plaintext)&&
            read_be16(plaintext.data())==1;
    }
    // Optional narrow wire-to-fields receive path for the configured
    // profile. A candidate stages eligibility for one bootstrap ACK and
    // is retained privately for comparison at key preparation. It does
    // not establish trust or activate the session.
    [[nodiscard]] UdpNegotiationInput receive_owned_negotiation(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,
        LegacyHandshakeFields& fields) noexcept
    {return receive_negotiation(attempt_id,now,raw,scratch,ClientHandshakeMode::legacy,fields);}
    [[nodiscard]] UdpNegotiationInput receive_owned_negotiation(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,
        ModernHandshakeFields& fields) noexcept
    {return receive_negotiation(attempt_id,now,raw,scratch,ClientHandshakeMode::modern,fields);}
    // Preferred receive path for a connection owner that needs no borrowed
    // negotiation fields. The configured mode selects the decoder, and
    // only the retained bounded transcript is authoritative.
    [[nodiscard]] UdpNegotiationInput receive_owned_negotiation(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
    {
        if(!attempt_id||attempt_id!=attempt())return UdpNegotiationInput::stale;
        if(!owned_mode_)return UdpNegotiationInput::invalid;
        if(*owned_mode_==ClientHandshakeMode::legacy){
            LegacyHandshakeFields fields{};
            return receive_owned_negotiation(attempt_id,now,raw,scratch,fields);
        }
        ModernHandshakeFields fields{};
        return receive_owned_negotiation(attempt_id,now,raw,scratch,fields);
    }
    // Only before modern clientek staging or session activation: an exact
    // duplicate of the retained initial wire can request a retransmission.
    // No reparse, replacement, new counter or additional key preparation.
    // Do not drain input here once clientek may have produced an early ACK.
    [[nodiscard]] UdpNegotiationInput receive_initial_retry(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw) noexcept
    {
        using R=UdpNegotiationInput;using S=UdpSocket::State;
        if(!attempt_id||attempt_id!=attempt())return R::stale;
        if(!initial_candidate_||session_.active()||clientek_.active()||clientek_accepted_)
            return R::invalid;
        if(!check_owned_handshake(attempt_id,now))return R::failed;
        if(raw.size()<receive_buffer_limit)return R::invalid;
        const auto input=socket_.receive(raw.first(receive_buffer_limit));
        if(input.state==S::would_block)return R::would_block;
        if(input.state==S::failed){abort_init();return R::failed;}
        if(input.state!=S::ok)return R::ignored;
        const auto packet=parse_datagram(Direction::server_to_client,raw.first(input.size));
        if(!packet||packet->header.type!=Type::command)return R::ignored;
        const auto id=packet->header.packet_id;
        if(id>=initial_count_||!same_bytes(raw.first(input.size),
            std::span{initial_wires_[id]}.first(initial_sizes_[id])))return R::ignored;
        if(initial_ack_sent_){initial_retry_id_=id;initial_ack_pending_=true;}
        return R::duplicate;
    }
    // One fixed initial ACK on the same socket, using the public bootstrap
    // key. Would-block leaves the transition pending; successful local
    // transport acceptance consumes outgoing ACK ID 0 only once. Exact
    // duplicate-triggered retries are coalesced and rate limited. No peer proof.
    [[nodiscard]] std::optional<CommandIoSchedule> initial_ack_schedule(
        std::uint64_t attempt_id,std::uint64_t now) const noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!initial_candidate_||!owned_deadline_ms_||
            session_.active()||clientek_.active()||clientek_accepted_)return std::nullopt;
        if(now<owned_last_ms_||now>=*owned_deadline_ms_)return CommandIoSchedule{false,now};
        if(initial_ack_pending_&&now<initial_ack_next_ms_)
            return CommandIoSchedule{false,std::min(initial_ack_next_ms_,*owned_deadline_ms_)};
        return CommandIoSchedule{initial_ack_pending_,*owned_deadline_ms_};
    }
    [[nodiscard]] ReliablePoll poll_initial_ack(std::uint64_t attempt_id,std::uint64_t now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!initial_candidate_||session_.active()||
            clientek_.active()||clientek_accepted_)return ReliablePoll::failed;
        if(!check_owned_handshake(attempt_id,now))return ReliablePoll::failed;
        if(!initial_ack_pending_)return ReliablePoll::idle;
        if(now<initial_ack_next_ms_)return ReliablePoll::wait;
        const auto id=initial_ack_sent_?initial_retry_id_:initial_acked_;
        const auto payload=encode_ack(id);
        std::array<std::uint8_t,mac_size+header_size(Direction::client_to_server)+2> wire{};
        const auto size=seal_bootstrap_packet(Direction::client_to_server,
            Header{id,0,Type::ack,0},payload,wire);
        if(!size){abort_init();return ReliablePoll::failed;}
        const auto result=socket_.send(std::span{wire}.first(*size));
        if(result.state==UdpSocket::State::would_block)return ReliablePoll::blocked;
        if(result.state!=UdpSocket::State::ok){abort_init();return ReliablePoll::failed;}
        if(!initial_ack_sent_){
            ++initial_acked_;initial_ack_sent_=initial_acked_==initial_count_;
        }
        initial_ack_pending_=!initial_ack_sent_;
        initial_ack_next_ms_=initial_ack_sent_?
            now+std::min(std::uint64_t{1000},*owned_deadline_ms_-now):now;
        return ReliablePoll::sent;
    }
    // Called only after external bootstrap completes on THIS socket.
    // Modern mode requires clientek already committed externally.
    // Failure closes the endpoint; no retry with the old negotiated key.
    [[nodiscard]] std::optional<std::uint64_t> begin_trusted(ClientHandshakeMode mode,
        std::uint64_t now,std::uint64_t deadline,std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared,
        std::string_view clientinit) noexcept
    {
        if(fd()<0||session_.active()||init_active_||clientek_.active()||owned_pending_.ready()||identity_reply_)return std::nullopt;
        return activate_trusted(mode,now,deadline,alpha,beta,shared,clientinit);
    }
    // Legacy preparation directly into this transport's private one-shot
    // storage. The callback validates the peer and derives fresh inputs;
    // it must not throw, retain the reference or reenter the driver.
    // Failed preparation wipes partial inputs. Closing or reopening the
    // endpoint invalidates prepared keys even when no session was activated.
    template<class Prepare>
    [[nodiscard]] bool prepare_pending(std::uint64_t attempt_id,Prepare&& prepare) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_active_||
            clientek_.active()||clientek_accepted_||owned_pending_.ready()||identity_reply_)return false;
        if(!prepare(owned_pending_)||owned_pending_.mode()!=ClientHandshakeMode::legacy){
            owned_pending_.reset();return false;
        }
        return true;
    }
    // Preferred legacy negotiation following the identity-owned Init1.
    // Trust must be provisioned independently of the untrusted wire fields.
    [[nodiscard]] bool prepare_legacy_from_init(std::uint64_t attempt_id,
        const Identity& identity,const PublicPoint& pinned,
        const LegacyHandshakeFields& fields,std::uint64_t now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!identity_reply_||session_.active()||
            init_active_||clientek_.active()||clientek_accepted_||owned_pending_.ready())return false;
        if(!check_owned_handshake(attempt_id,now))return false;
        if(owned_mode_&&*owned_mode_!=ClientHandshakeMode::legacy){abort_init();return false;}
        if(owned_mode_&&(!initial_candidate_||!initial_ack_sent_))return false;
        if(!same_init_identity(identity)||(owned_mode_&&!matches_initial_legacy(fields))||
            !prepare_pinned_legacy_session(identity,init_alpha_,pinned,fields,owned_pending_)){
            abort_init();return false;
        }
        return true;
    }
    // Modern path (requires the optional libsodium backend when used).
    // Derive the inputs and sign the matching proof in the same operation,
    // then seal that exact command privately. No caller-supplied clientek
    // text, independent proof substitution, or downgrade on failure.
    // The caller supplies the independently provisioned pin, trusted Unix
    // time and fresh alpha from this attempt's Init1 exchange.
    [[nodiscard]] bool prepare_modern_and_stage(std::uint64_t attempt_id,
        std::uint64_t now,std::uint64_t deadline,TemporaryKey& temporary,
        const Identity& identity,std::span<const std::uint8_t,65> pinned_point,
        std::span<const std::uint8_t> presented_der,std::span<const std::uint8_t> license,
        std::span<const std::uint8_t> server_proof,std::uint64_t unix_seconds,
        std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_active_||
            clientek_.active()||clientek_accepted_||owned_pending_.ready())return false;
        if(!modern_key_available()){temporary.reset();abort_init();return false;}
        if(identity_reply_){
            if(!check_owned_handshake(attempt_id,now)){temporary.reset();return false;}
            if(owned_mode_&&*owned_mode_!=ClientHandshakeMode::modern){
                temporary.reset();abort_init();return false;
            }
            if(owned_mode_&&(!initial_candidate_||!initial_ack_sent_))return false;
            if(owned_mode_&&!matches_initial_modern(presented_der,license,server_proof,beta)){
                temporary.reset();abort_init();return false;
            }
            deadline=std::min(deadline,*owned_deadline_ms_);
        }
        if(deadline<=now||deadline-now>ClientEkExchange::max_duration_ms)return false;
        if(identity_reply_&&(!same_init_identity(identity)||alpha.size()!=init_alpha_.size()||
            !std::equal(alpha.begin(),alpha.end(),init_alpha_.begin()))){
            temporary.reset();abort_init();return false;
        }
        ClientEkProof proof{};
        std::array<char,320> command{};
        if(!prepare_modern_session(temporary,identity,pinned_point,presented_der,license,
            server_proof,unix_seconds,alpha,beta,owned_pending_,proof)){
            abort_init();return false;
        }
        const auto size=build_clientek_command(proof,command);
        if(!size||!clientek_.stage(attempt_id,now,deadline,
            std::string_view(command.data(),*size))){
            abort_init();return false;
        }
        return true;
    }
    // No externally supplied alpha for the preferred identity-owned path.
    [[nodiscard]] bool prepare_modern_from_init(std::uint64_t attempt_id,
        std::uint64_t now,std::uint64_t deadline,TemporaryKey& temporary,
        const Identity& identity,const PublicPoint& pinned,
        const ModernHandshakeFields& fields,std::uint64_t unix_seconds) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!identity_reply_||init_active_||
            session_.active()||clientek_.active()||clientek_accepted_||owned_pending_.ready())return false;
        if(!fields.omega_size||fields.omega_size>fields.omega.size()||
            !fields.license_size||fields.license_size>fields.license.size()||
            !fields.proof_size||fields.proof_size>fields.proof.size()){
            temporary.reset();abort_init();return false;
        }
        return prepare_modern_and_stage(attempt_id,now,deadline,temporary,identity,pinned,
            std::span{fields.omega}.first(fields.omega_size),
            std::span{fields.license}.first(fields.license_size),
            std::span{fields.proof}.first(fields.proof_size),unix_seconds,init_alpha_,fields.beta);
    }
    // Preferred owned preparation: no caller-supplied negotiation fields
    // or temporary private key. The pin and wall time remain independent
    // trusted inputs. Run this bounded crypto work off the shared reactor
    // while preserving exclusive serialized ownership of this driver.
    [[nodiscard]] bool prepare_owned_negotiation(std::uint64_t attempt_id,
        std::uint64_t now,const Identity& identity,const PublicPoint& pinned,
        std::uint64_t unix_seconds) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!owned_mode_||!identity_reply_||
            init_active_||session_.active()||owned_pending_.ready()||
            clientek_.active()||clientek_accepted_)return false;
        if(!check_owned_handshake(attempt_id,now))return false;
        if(!initial_candidate_||!initial_ack_sent_)return false;
        const auto text=initial_text();
        if(*owned_mode_==ClientHandshakeMode::legacy){
            LegacyHandshakeFields fields{};
            if(!parse_initial_text(text,fields)){abort_init();return false;}
            return prepare_legacy_from_init(attempt_id,identity,pinned,fields,now);
        }
        ModernHandshakeFields fields{};
        TemporaryKey temporary;
        if(!modern_key_available()||!parse_initial_text(text,fields)||
            !temporary.generate()){
            abort_init();return false;
        }
        const auto deadline=now+std::min(ClientEkExchange::max_duration_ms,*owned_deadline_ms_-now);
        return prepare_modern_from_init(attempt_id,now,deadline,temporary,identity,pinned,fields,unix_seconds);
    }
    // This point is a candidate from this attempt's retained datagram.
    // The usual proof, key derivation and encrypted confirmation still apply.
    [[nodiscard]] bool offered_public_point(std::uint64_t attempt_id,PublicPoint& point) const noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!owned_mode_||!initial_candidate_||!initial_ack_sent_)
            return false;
        const auto text=initial_text();
        if(*owned_mode_==ClientHandshakeMode::legacy){
            LegacyHandshakeFields fields{};
            return parse_initial_text(text,fields)&&
                Identity::parse_public_der(std::span{fields.omega}.first(fields.omega_size),point);
        }
        ModernHandshakeFields fields{};
        return parse_initial_text(text,fields)&&
            Identity::parse_public_der(std::span{fields.omega}.first(fields.omega_size),point);
    }
    [[nodiscard]] std::optional<std::uint64_t> activate_prepared(std::uint64_t attempt_id,
        std::uint64_t now,std::uint64_t deadline,std::string_view clientinit) noexcept
    {return activate_pending(attempt_id,owned_pending_,now,deadline,clientinit);}
    // Preferred staged path with a hard deadline and exact wire retries.
    [[nodiscard]] bool stage_clientek(std::uint64_t attempt_id,std::uint64_t now,
        std::uint64_t deadline,std::string_view command) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_active_||clientek_accepted_||
            owned_pending_.ready()||identity_reply_)
            return false;
        return clientek_.stage(attempt_id,now,deadline,command);
    }
    [[nodiscard]] std::optional<CommandIoSchedule> clientek_schedule(
        std::uint64_t attempt_id,std::uint64_t now) const noexcept
    {return attempt_id&&attempt_id==attempt()?clientek_.schedule(attempt_id,now):std::nullopt;}
    [[nodiscard]] ReliablePoll poll_clientek(std::uint64_t attempt_id,std::uint64_t now) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||!clientek_.active())return ReliablePoll::failed;
        if(identity_reply_&&!check_owned_handshake(attempt_id,now))return ReliablePoll::failed;
        const auto result=clientek_.poll(attempt_id,now,send_wire,&socket_);
        if(result==ReliablePoll::failed)abort_init();
        return result;
    }
    // Owned modern path: local send acceptance alone is insufficient.
    // Wait for a session-key ACK targeting clientek (command ID 1).
    // No fallback to public ACK, no exposure of pending secret material.
    [[nodiscard]] UdpNegotiationInput receive_clientek_ack(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw) noexcept
    {
        using R=UdpNegotiationInput;using S=UdpSocket::State;
        if(!attempt_id||attempt_id!=attempt())return R::stale;
        if(owned_mode_!=ClientHandshakeMode::modern||!clientek_.accepted()||
            !owned_pending_.ready()||clientek_verified_||session_.active())return R::invalid;
        if(!check_owned_handshake(attempt_id,now))return R::failed;
        if(raw.size()<receive_buffer_limit)return R::invalid;
        const auto input=socket_.receive(raw.first(receive_buffer_limit));
        if(input.state==S::would_block)return R::would_block;
        if(input.state==S::failed){abort_init();return R::failed;}
        if(input.state!=S::ok||!owned_pending_.verifies_clientek_ack(raw.first(input.size)))return R::ignored;
        clientek_verified_=true;return R::candidate;
    }
    // Send canonical clientek via the actual connected transport, once.
    // The external owner prepares the proof with pinned modern material.
    // Would-block leaves acceptance false; caller retries identical text.
    [[nodiscard]] UdpSocket::Result send_clientek(std::uint64_t attempt_id,
        std::string_view command) noexcept
    {
        using S=UdpSocket::State;
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_active_||clientek_accepted_||clientek_.active()||owned_pending_.ready()||identity_reply_)
            return {S::invalid,0,EBUSY};
        ParsedCommandText p{};
        if(!parse_command_text(command,CommandTextKind::named,p)||p.name!="clientek"||
            p.row_count!=1||p.field_count!=2||p.option_count||
            !((p.fields[0].key=="ek"&&p.fields[1].key=="proof")||
              (p.fields[1].key=="ek"&&p.fields[0].key=="proof"))||
            p.fields[0].value.empty()||p.fields[1].value.empty())
            return {S::invalid,0,EINVAL};
        std::array<std::uint8_t,normal_outgoing_limit> wire{};
        const auto size=seal_bootstrap_packet(Direction::client_to_server,
            Header{1,0,Type::command,static_cast<std::uint8_t>(Flag::new_protocol)},
            {reinterpret_cast<const std::uint8_t*>(command.data()),command.size()},wire);
        if(!size)return {S::invalid,0,EINVAL};
        const auto result=bootstrap_send(std::span{wire}.first(*size));
        if(result.state==S::ok)clientek_accepted_=true;
        return result;
    }
    // Preferred attempt-checked handoff. No external send attestation.
    // The owner still must prepare keys for this exact attempt.
    [[nodiscard]] std::optional<std::uint64_t> activate_pending(std::uint64_t attempt_id,
        PendingSessionKeys& pending,std::uint64_t now,std::uint64_t deadline,
        std::string_view clientinit) noexcept
    {
        if(!attempt_id||attempt_id!=attempt()||session_.active()||init_active_||!pending.ready()||
            ((owned_pending_.ready()||identity_reply_)&& &pending!=&owned_pending_))
            return std::nullopt;
        if(identity_reply_){
            if(!check_owned_handshake(attempt_id,now))return std::nullopt;
            deadline=std::min(deadline,*owned_deadline_ms_);
        }
        if(clientek_.active()){
            if(pending.mode()!=ClientHandshakeMode::modern||
                (owned_mode_==ClientHandshakeMode::modern&&!clientek_verified_))return std::nullopt;
            if(!clientek_.finish(attempt_id,now)){
                if(!clientek_.active())abort_init();
                return std::nullopt;
            }
            clientek_accepted_=true;
        }
        if((pending.mode()==ClientHandshakeMode::modern)!=clientek_accepted_)
            return std::nullopt;
        return begin_pending(pending,clientek_accepted_,now,deadline,clientinit);
    }
    // Explicit one-shot key handoff. The owner must bind pending keys to
    // this endpoint and attempt, and attest actual clientek acceptance in
    // modern mode. Application readiness still requires EAX initserver.
    [[nodiscard]] std::optional<std::uint64_t> begin_pending(PendingSessionKeys& pending,
        bool clientek_sent,std::uint64_t now,std::uint64_t deadline,
        std::string_view clientinit) noexcept
    {
        if(fd()<0||session_.active()||init_active_||clientek_.active()||!pending.ready()||
            ((owned_pending_.ready()||identity_reply_)&& &pending!=&owned_pending_))return std::nullopt;
        return pending.consume([&](ClientHandshakeMode mode,
            std::span<const std::uint8_t> alpha,std::span<const std::uint8_t> beta,
            std::span<const std::uint8_t> shared) noexcept -> std::optional<std::uint64_t> {
            if((mode==ClientHandshakeMode::modern)!=clientek_sent){
                abort_init();return std::nullopt;
            }
            return activate_trusted(mode,now,deadline,alpha,beta,shared,clientinit);
        });
    }
    [[nodiscard]] bool close(std::uint64_t id) noexcept
    {
        if(!session_.close(id))return false;
        socket_.close();return true;
    }
    // Post-key readiness only; external bootstrap has separate timers.
    // Do not register POLLOUT unconditionally for a UDP socket.
    [[nodiscard]] bool read_interest(std::uint64_t id) const noexcept
    {return matches(id)&&session_.read_interest();}
    [[nodiscard]] bool command_actionable(std::uint64_t id,Type lane) const noexcept
    {return matches(id)&&session_.command_actionable(lane);}
    [[nodiscard]] bool check_session_time(std::uint64_t id,std::uint64_t now) noexcept
    {
        if(!matches(id))return false;
        if(!session_.check_time(id,now)){socket_.close();return false;}
        return true;
    }
    [[nodiscard]] std::optional<CommandIoSchedule> schedule(std::uint64_t id,
        std::uint64_t now) const noexcept
    {return matches(id)?session_.schedule(id,now):std::nullopt;}
    // Optional receipt describes the exact datagram accepted by the
    // kernel AND committed by this session poll. It is not peer delivery.
    // Always clear caller storage on wait, blocked, failed or stale calls.
    [[nodiscard]] ReliablePoll poll_send(std::uint64_t id,std::uint64_t now,
        std::optional<Header>* transmitted=nullptr) noexcept
    {
        if(transmitted)transmitted->reset();
        if(!matches(id))return ReliablePoll::failed;
        ReceiptContext context{&socket_,{},stats_,now};
        const auto result=session_.poll(id,now,send_with_receipt,&context);
        if(result==ReliablePoll::sent&&transmitted)*transmitted=context.header;
        if(result==ReliablePoll::failed){(void)session_.close(id);socket_.close();}
        return result;
    }
    // Require full disjoint buffers so truncated UDP input is consumed
    // and discarded without leaking partial data to the command decoder.
    // Invalid caller storage does not consume any datagram.
    [[nodiscard]] UdpCommandInput receive_one(std::uint64_t id,std::uint64_t now,
        std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,
        IncomingVoiceSink voice={}) noexcept
    {
        using R=UdpCommandInput;using S=UdpSocket::State;
        if(!matches(id))return R::stale;
        if(!session_.check_time(id,now)){socket_.close();return R::failed;}
        if(!session_.read_interest())return R::invalid;
        if(raw.size()<receive_buffer_limit||scratch.size()<receive_buffer_limit||
            byte_spans_overlap(raw.first(receive_buffer_limit),scratch.first(receive_buffer_limit)))
            return R::invalid;
        const auto received=socket_.receive(raw.first(receive_buffer_limit));
        if(received.state==S::would_block)return R::would_block;
        if(received.state==S::truncated||received.state==S::invalid)return R::ignored;
        if(received.state!=S::ok){(void)close(id);return R::failed;}
        const auto result=session_.receive(id,now,raw.first(received.size),scratch.first(receive_buffer_limit),voice);
        if(!session_.active()){socket_.close();return R::failed;}
        if(stats_&&(result==CommandSessionInput::admitted||result==CommandSessionInput::duplicate||
            result==CommandSessionInput::control||result==CommandSessionInput::voice)){
            auto view=parse_datagram(Direction::server_to_client,raw.first(received.size));
            if(view)(void)stats_->log(Direction::server_to_client,view->header.type,received.size,now);
        }
        switch(result){
        case CommandSessionInput::admitted:return R::admitted;
        case CommandSessionInput::duplicate:return R::duplicate;
        case CommandSessionInput::control:return R::control;
        case CommandSessionInput::voice:return R::voice;
        case CommandSessionInput::bootstrap_ack:return R::bootstrap_ack;
        case CommandSessionInput::ignored:return R::ignored;
        case CommandSessionInput::stale:return R::stale;
        case CommandSessionInput::failed:(void)close(id);return R::failed;
        }
        (void)close(id);return R::failed;
    }
    [[nodiscard]] bool discard_staged_voice(std::uint64_t id,std::uint64_t now) noexcept
    {
        if(!matches(id))return false;
        const auto result=session_.discard_staged_voice(id,now);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] VoiceStageStatus stage_voice(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,std::span<const std::uint8_t> audio) noexcept
    {
        if(!matches(id))return VoiceStageStatus::not_ready;
        const auto result=session_.stage_voice(id,now,codec,audio);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] VoiceStageStatus stage_whisper(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept
    {
        if(!matches(id))return VoiceStageStatus::not_ready;
        const auto result=session_.stage_whisper(id,now,codec,channels,clients,audio);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] VoiceStageStatus stage_group_whisper(std::uint64_t id,std::uint64_t now,
        VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept
    {
        if(!matches(id))return VoiceStageStatus::not_ready;
        const auto result=session_.stage_group_whisper(id,now,codec,type,target,target_id,audio);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] TrackedSendResult request(std::uint64_t id,std::uint64_t now,
        std::string_view command,std::span<const CommandField> fields,
        std::uint64_t token,std::uint64_t timeout,std::span<char> scratch) noexcept
    {
        if(!matches(id))return {TrackedSendStatus::not_ready,{}};
        const auto result=session_.request(id,now,command,fields,token,timeout,scratch);
        if(!session_.active())socket_.close();
        return result;
    }
    [[nodiscard]] CommandSessionMessage take(std::uint64_t id,std::uint64_t now,Type lane,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        if(!matches(id))return {};
        const auto result=session_.take(id,now,lane,assembled,text);
        if(!session_.active())socket_.close();
        return result;
    }
private:
    [[nodiscard]] ReliablePoll send_init_datagram(InitTime now) noexcept
    {
        if(!init_.write_interest(now))return ReliablePoll::wait;
        std::array<std::uint8_t,normal_outgoing_limit> raw{};
        const auto size=init_.prepare_datagram(now,raw);
        if(!size){abort_init();return ReliablePoll::failed;}
        const auto result=socket_.send(std::span{raw}.first(*size));
        if(result.state==UdpSocket::State::would_block)return ReliablePoll::blocked;
        if(result.state!=UdpSocket::State::ok||!init_.commit_send(now)){
            abort_init();return ReliablePoll::failed;
        }
        return ReliablePoll::sent;
    }
    [[nodiscard]] bool matches_init(std::uint64_t attempt_id) const noexcept
    {return init_active_&&attempt_id&&attempt_id==attempt();}
    template<class Fields>
    [[nodiscard]] UdpNegotiationInput receive_negotiation(std::uint64_t attempt_id,
        std::uint64_t now,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch,
        ClientHandshakeMode mode,Fields& fields) noexcept
    {
        using R=UdpNegotiationInput;using S=UdpSocket::State;
        fields={};
        if(!attempt_id||attempt_id!=attempt())return R::stale;
        if(!owned_mode_||*owned_mode_!=mode||!identity_reply_||init_active_||
            session_.active()||owned_pending_.ready()||clientek_.active()||clientek_accepted_||initial_candidate_)
            return R::invalid;
        if(!check_owned_handshake(attempt_id,now))return R::failed;
        if(raw.size()<receive_buffer_limit||scratch.size()<receive_buffer_limit||
            byte_spans_overlap(raw.first(receive_buffer_limit),scratch.first(receive_buffer_limit)))
            return R::invalid;
        const auto input=receive_owned_bootstrap(attempt_id,now,raw);
        if(input.state==S::would_block)return R::would_block;
        if(input.state==S::failed)return R::failed;
        if(input.state!=S::ok)return R::ignored;
        if(input.size>normal_outgoing_limit)return R::ignored;
        const auto wire=raw.first(input.size);
        const auto opened=open_bootstrap_packet(Direction::server_to_client,wire,scratch);
        if(!opened||opened->header.type!=Type::command||!opened->size||
            (opened->header.flags&~(static_cast<unsigned>(Flag::new_protocol)|
                static_cast<unsigned>(Flag::compressed)|static_cast<unsigned>(Flag::fragmented)))!=0)
            return R::ignored;
        const auto id=opened->header.packet_id;
        if(id>=initial_fragment_limit)return R::ignored;
        if(initial_sizes_[id]){
            if(same_bytes(wire,std::span{initial_wires_[id]}.first(initial_sizes_[id])))return R::duplicate;
            bootstrap_diagnostic_.issue=BootstrapIssue::conflicting_fragment;
            abort_init();return R::failed;
        }
        const auto received=initial_assembly_.insert(opened->header,0,scratch.first(opened->size));
        if(received.state!=CommandAssembly::Input::accepted)return R::ignored;
        std::copy(wire.begin(),wire.end(),initial_wires_[id].begin());
        initial_sizes_[id]=input.size;++bootstrap_diagnostic_.accepted;
        std::array<std::uint8_t,handshake_detail::initial_text_limit> assembled{};
        const auto message=initial_assembly_.take(assembled);
        if(message.state==CommandAssembly::Output::wait)return R::ignored;
        if(message.state!=CommandAssembly::Output::ready){bootstrap_diagnostic_.issue=BootstrapIssue::reassembly;abort_init();return R::failed;}
        initial_count_=initial_assembly_.window().base();
        // Reject unrelated trailing fragments; only a single negotiation
        // message is allowed before activation.
        if(!initial_count_||initial_count_>initial_fragment_limit||initial_assembly_.occupied()){
            bootstrap_diagnostic_.issue=BootstrapIssue::trailing_fragment;
            abort_init();return R::failed;
        }
        if(message.compressed){
            const auto expanded=QuickLzDecoder::decode(std::span{assembled}.first(message.size),initial_text_);
            if(expanded.status!=QuickLzDecoder::Status::ok||!expanded.size){bootstrap_diagnostic_.issue=BootstrapIssue::compression;abort_init();return R::failed;}
            initial_text_size_=expanded.size;
        }else{
            std::copy_n(assembled.begin(),message.size,initial_text_.begin());
            initial_text_size_=message.size;
        }
        if(initial_text_size_&&initial_text_[initial_text_size_-1]==0)--initial_text_size_;
        if(!parse_initial_text(initial_text(),fields)){bootstrap_diagnostic_.issue=BootstrapIssue::negotiation_fields;abort_init();return R::failed;}
        initial_candidate_=initial_ack_pending_=true;
        initial_ack_next_ms_=now;init_.reset();return R::candidate;
    }
    static bool parse_initial_text(std::string_view text,LegacyHandshakeFields& fields) noexcept
    {return parse_legacy_handshake(text,fields);}
    static bool parse_initial_text(std::string_view text,ModernHandshakeFields& fields) noexcept
    {return parse_modern_handshake(text,fields);}
    [[nodiscard]] std::string_view initial_text() const noexcept
    {return {reinterpret_cast<const char*>(initial_text_.data()),initial_text_size_};}
    static bool same_bytes(std::span<const std::uint8_t> a,
        std::span<const std::uint8_t> b) noexcept
    {return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin());}
    [[nodiscard]] bool matches_initial_legacy(const LegacyHandshakeFields& fields) const noexcept
    {
        if(!initial_text_size_||fields.omega_size>fields.omega.size())return false;
        LegacyHandshakeFields received{};
        return parse_initial_text(initial_text(),received)&&
            fields.alpha==received.alpha&&fields.beta==received.beta&&
            same_bytes(std::span{fields.omega}.first(fields.omega_size),
                std::span{received.omega}.first(received.omega_size));
    }
    [[nodiscard]] bool matches_initial_modern(std::span<const std::uint8_t> omega,
        std::span<const std::uint8_t> license,std::span<const std::uint8_t> proof,
        std::span<const std::uint8_t> beta) const noexcept
    {
        if(!initial_text_size_)return false;
        ModernHandshakeFields received{};
        return parse_initial_text(initial_text(),received)&&
            same_bytes(beta,received.beta)&&same_bytes(omega,std::span{received.omega}.first(received.omega_size))&&
            same_bytes(license,std::span{received.license}.first(received.license_size))&&
            same_bytes(proof,std::span{received.proof}.first(received.proof_size));
    }
    [[nodiscard]] bool same_init_identity(const Identity& identity) const noexcept
    {PublicPoint point{};return identity.public_point(point)&&point==init_identity_;}
    void clear_identity_reply() noexcept
    {
        OPENSSL_cleanse(init_alpha_.data(),init_alpha_.size());init_identity_.fill(0);identity_reply_=false;
        init_attempt_deadline_={};owned_deadline_ms_.reset();owned_last_ms_=0;owned_mode_.reset();
        OPENSSL_cleanse(initial_wires_.data(),sizeof(initial_wires_));initial_sizes_.fill(0);
        OPENSSL_cleanse(initial_text_.data(),initial_text_.size());initial_text_size_=0;
        initial_assembly_.reset();initial_count_=initial_acked_=initial_retry_id_=0;
        clientek_verified_=false;
        initial_candidate_=initial_ack_sent_=initial_ack_pending_=false;initial_ack_next_ms_=0;
    }
    [[nodiscard]] std::optional<std::uint64_t> activate_trusted(ClientHandshakeMode mode,
        std::uint64_t now,std::uint64_t deadline,std::span<const std::uint8_t> alpha,
        std::span<const std::uint8_t> beta,std::span<const std::uint8_t> shared,
        std::string_view clientinit) noexcept
    {
        if(owned_mode_&&(!initial_candidate_||!initial_ack_sent_)){abort_init();return std::nullopt;}
        const auto result=session_.begin_trusted(mode,now,deadline,alpha,beta,shared,clientinit,initial_acked_,
            mode==ClientHandshakeMode::modern&&clientek_accepted_&&!clientek_verified_);
        if(!result)abort_init();else clear_identity_reply();
        return result;
    }
    void abort_init() noexcept
    {init_.reset();clientek_.reset();owned_pending_.reset();clear_identity_reply();init_active_=false;clientek_accepted_=false;socket_.close();}
    [[nodiscard]] bool matches(std::uint64_t id) const noexcept
    {return fd()>=0&&session_.active()&&id==epoch();}
    static WireSend send_wire(void* context,std::span<const std::uint8_t> raw) noexcept
    {
        const auto result=static_cast<UdpSocket*>(context)->send(raw);
        if(result.state==UdpSocket::State::ok)return WireSend::accepted;
        if(result.state==UdpSocket::State::would_block)return WireSend::would_block;
        return WireSend::fatal;
    }
    struct ReceiptContext { UdpSocket* socket; std::optional<Header> header; NetworkStats* stats; std::uint64_t now; };
    static WireSend send_with_receipt(void* opaque,std::span<const std::uint8_t> raw) noexcept
    {
        auto& context=*static_cast<ReceiptContext*>(opaque);
        const auto result=send_wire(context.socket,raw);
        if(result==WireSend::accepted){
            const auto view=parse_datagram(Direction::client_to_server,raw);
            if(view){
                context.header=view->header;
                if(context.stats)(void)context.stats->log(Direction::client_to_server,view->header.type,raw.size(),context.now);
            }
        }
        return result;
    }
    BootstrapDiagnostic bootstrap_diagnostic_{};
    UdpSocket socket_;
    NetworkStats* stats_=nullptr;
    InitWireExchange init_;
    ClientEkExchange clientek_;
    PendingSessionKeys owned_pending_;
    InitAlpha init_alpha_{};
    PublicPoint init_identity_{};
    bool identity_reply_=false;
    bool initial_candidate_=false,initial_ack_sent_=false,initial_ack_pending_=false;
    std::uint64_t initial_ack_next_ms_=0;
    static constexpr std::size_t initial_fragment_limit=32;
    CommandAssembly initial_assembly_{Type::command};
    std::array<std::array<std::uint8_t,normal_outgoing_limit>,initial_fragment_limit> initial_wires_{};
    std::array<std::size_t,initial_fragment_limit> initial_sizes_{};
    std::array<std::uint8_t,handshake_detail::initial_text_limit> initial_text_{};
    std::size_t initial_text_size_=0;
    std::uint16_t initial_count_=0,initial_acked_=0,initial_retry_id_=0;
    std::optional<ClientHandshakeMode> owned_mode_;
    InitTime init_attempt_deadline_{};
    std::optional<std::uint64_t> owned_deadline_ms_;
    std::uint64_t owned_last_ms_=0;
    std::uint64_t attempt_=0;
    bool init_active_=false,init_used_=false,clientek_accepted_=false,clientek_verified_=false;
    ClientCommandSession<SendCapacity,AckCapacity> session_;
};
} // namespace mssv::ts
#endif
