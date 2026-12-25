// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_OWNED_RECONNECT_H
#define MSSV_TS_OWNED_RECONNECT_H
#include "mssv/ts_owned_connection.h"
#include "mssv/ts_reconnect_config.h"

namespace mssv::ts {
// The caller supplies a freshly resolved, independently trusted endpoint
// (same configured pin), timestamp and clientinit for each launch. No
// credentials are retained by the reconnect policy during the wait.
struct ReconnectLaunch {
    const sockaddr* endpoint;
    socklen_t length;
    ClientHandshakeMode mode;
    std::uint32_t timestamp;
    InitState::Time deadline;
    std::string_view clientinit;
};
// Passive snapshot; recover/report/confirm are owner actions, not socket
// readiness. A due retry is suppressed until abandoned work is recovered.
struct OwnedReconnectPlan {
    std::uint64_t epoch=0;
    ReconnectPhase phase=ReconnectPhase::stopped;
    std::optional<OwnedConnectionPlan> transport;
    std::optional<std::uint64_t> retry_deadline_ms;
    bool recover=false,report_failure=false,confirm=false;
};
// Serialized lifecycle adapter. Logical retry epochs are distinct from
// UDP attempts and authenticated session epochs. Only this adapter may
// start/stop the borrowed connection while attached; the caller drives
// its I/O/work/take/request methods, then reports confirmed/failure with
// the captured logical epoch. No implicit mapping of generic failures to
// kick, ban, timeout or error. No sleeps, threads, DNS or fallback.
template<std::size_t SendCapacity=128,std::size_t AckCapacity=128>
class OwnedReconnect final {
public:
    using Time=InitState::Time;
    using Connection=OwnedConnection<SendCapacity,AckCapacity>;
    explicit OwnedReconnect(Connection& connection,
        const ReconnectConfig& config) noexcept :connection_(connection),config_(config){}
    OwnedReconnect(const OwnedReconnect&)=delete;
    OwnedReconnect& operator=(const OwnedReconnect&)=delete;
    [[nodiscard]] ReconnectPhase phase() const noexcept {return schedule_.phase();}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return schedule_.epoch();}
    [[nodiscard]] std::uint64_t transport_attempt() const noexcept {return transport_attempt_;}
    [[nodiscard]] std::optional<std::uint64_t> deadline_ms() const noexcept {return schedule_.deadline();}
    [[nodiscard]] OwnedReconnectPlan plan(Time now) const noexcept
    {
        OwnedReconnectPlan out{};
        out.epoch=epoch();out.phase=phase();out.recover=connection_.has_abandoned();
        if(out.phase==ReconnectPhase::waiting){
            if(!out.recover)out.retry_deadline_ms=deadline_ms();
            return out;
        }
        if(out.phase==ReconnectPhase::attempt||out.phase==ReconnectPhase::connected){
            if(transport_attempt_&&connection_.attempt()==transport_attempt_)
                out.transport=connection_.plan(transport_attempt_,now);
            out.report_failure=!out.transport.has_value();
            out.confirm=out.phase==ReconnectPhase::attempt&&out.transport&&connection_.ready();
        }
        return out;
    }
    // Checked transport forwarding for a shared dispatcher. Logical
    // and transport identifiers must both match the original registration.
    [[nodiscard]] OwnedConnectionIo service_io(std::uint64_t id,std::uint64_t attempt,Time now,
        bool readable,bool writable,std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt())
            return {OwnedHandshakeStep::stale,{}};
        if(!valid_time(now))return {OwnedHandshakeStep::invalid,{}};
        last_now_=now;
        return connection_.service_io(attempt,now,readable,writable,raw,scratch);
    }
    // Only the exclusive connection owner may call this, including when
    // ownership has temporarily transferred to a worker.
    [[nodiscard]] OwnedHandshakeStep service_work(std::uint64_t id,std::uint64_t attempt,Time now,
        std::uint64_t unix_seconds,std::size_t puzzle_budget,std::stop_token stop={}) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt())
            return OwnedHandshakeStep::stale;
        if(!valid_time(now))return OwnedHandshakeStep::invalid;
        last_now_=now;
        return connection_.service_work(attempt,now,unix_seconds,puzzle_budget,stop);
    }
    // Application operations use both logical and transport identity.
    // Response views borrow caller/connection storage; consume before
    // further operations. Confirmation itself must be drained before
    // the owner can mark the lifecycle connected.
    [[nodiscard]] CommandSessionMessage take(std::uint64_t id,std::uint64_t attempt,Time now,
        Type lane,std::span<std::uint8_t> assembled,std::span<std::uint8_t> text) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            !valid_time(now))return {};
        last_now_=now;return connection_.take(attempt,now,lane,assembled,text);
    }
    // Attach only through the current confirmed logical and transport IDs.
    // The normal shared poll dispatcher then delivers authenticated voice.
    [[nodiscard]] bool attach_authenticated_voice(std::uint64_t id,std::uint64_t attempt,Time now,
        std::shared_ptr<AuthenticatedVoiceObserver> observer)noexcept{
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return false;
        last_now_=now;return connection_.attach_authenticated_voice(attempt,now,std::move(observer));
    }
    [[nodiscard]] bool detach_authenticated_voice(std::uint64_t id,std::uint64_t attempt)noexcept{
        return id==epoch()&&attempt==transport_attempt_&&connection_.detach_authenticated_voice(attempt);
    }
    // Only the confirmed, current logical epoch and transport attempt may
    // retire its unsent audio. The track owner checks its own generation.
    [[nodiscard]] bool discard_staged_voice(std::uint64_t id,std::uint64_t attempt,Time now) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return false;
        last_now_=now;return connection_.discard_staged_voice(attempt,now);
    }
    [[nodiscard]] VoiceStageStatus stage_voice(std::uint64_t id,std::uint64_t attempt,Time now,
        VoiceCodec codec,std::span<const std::uint8_t> audio) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return VoiceStageStatus::not_ready;
        last_now_=now;return connection_.stage_voice(attempt,now,codec,audio);
    }
    [[nodiscard]] VoiceStageStatus stage_whisper(std::uint64_t id,std::uint64_t attempt,Time now,
        VoiceCodec codec,std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients,
        std::span<const std::uint8_t> audio) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return VoiceStageStatus::not_ready;
        last_now_=now;return connection_.stage_whisper(attempt,now,codec,channels,clients,audio);
    }
    [[nodiscard]] VoiceStageStatus stage_group_whisper(std::uint64_t id,std::uint64_t attempt,Time now,
        VoiceCodec codec,WhisperGroupType type,WhisperGroupTarget target,std::uint64_t target_id,
        std::span<const std::uint8_t> audio) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return VoiceStageStatus::not_ready;
        last_now_=now;return connection_.stage_group_whisper(attempt,now,codec,type,target,target_id,audio);
    }
    [[nodiscard]] TrackedSendResult request(std::uint64_t id,std::uint64_t attempt,Time now,
        std::string_view command,std::span<const CommandField> fields,std::uint64_t token,
        std::uint64_t timeout,std::span<char> scratch) noexcept
    {
        if(id!=epoch()||!attempt||attempt!=transport_attempt_||attempt!=connection_.attempt()||
            phase()!=ReconnectPhase::connected||!valid_time(now))return {TrackedSendStatus::not_ready,{}};
        last_now_=now;return connection_.request(attempt,now,command,fields,token,timeout,scratch);
    }
    // Recovery remains available after stop/failure; retries cannot
    // advance the logical epoch until the abandoned request is drained.
    [[nodiscard]] std::optional<CommandRequest> recover(std::uint64_t id) noexcept
    {return id==epoch()&&id?connection_.take_abandoned():std::nullopt;}
    [[nodiscard]] bool start(Time now,const ReconnectLaunch& launch) noexcept
    {
        if(phase()!=ReconnectPhase::stopped||connection_.attempt()||connection_.has_abandoned()||
            !valid_time(now)||epoch()==std::numeric_limits<std::uint64_t>::max())return false;
        if(!schedule_.start(epoch()+1,*ticks(now)))return false;
        last_now_=now;return open(now,launch);
    }
    // A reactor must capture the waiting epoch when arming its timer.
    // A duplicate, premature or stale timer cannot consume a new retry.
    [[nodiscard]] bool retry(std::uint64_t waiting_epoch,Time now,const ReconnectLaunch& launch) noexcept
    {
        const auto due=deadline_ms();
        if(waiting_epoch!=epoch()||!due||connection_.attempt()||connection_.has_abandoned()||
            !valid_time(now)||*ticks(now)<*due||epoch()==std::numeric_limits<std::uint64_t>::max())return false;
        if(!schedule_.claim(epoch()+1,*ticks(now)))return false;
        last_now_=now;return open(now,launch);
    }
    [[nodiscard]] bool confirmed(std::uint64_t id,Time now) noexcept
    {
        if(id!=epoch()||!valid_time(now)||!transport_attempt_||
            connection_.attempt()!=transport_attempt_||!connection_.ready())return false;
        if(!schedule_.connected(id,*ticks(now)))return false;
        last_now_=now;return true;
    }
    // Report the reason independently of the transport's generic failure
    // result. A connection that already closed itself is accepted; a
    // different live transport attempt is never closed by this callback.
    [[nodiscard]] bool failed(std::uint64_t id,ReconnectReason reason,Time now) noexcept
    {
        if(id!=epoch()||(phase()!=ReconnectPhase::attempt&&phase()!=ReconnectPhase::connected)||
            !valid_time(now)||!transport_attempt_)return false;
        if(connection_.attempt()&&
            (connection_.attempt()!=transport_attempt_||!connection_.stop(transport_attempt_)))return false;
        transport_attempt_=0;
        if(!schedule_.failed(id,reason,*ticks(now),ReconnectConfig::lookup,&config_)){
            (void)schedule_.stop(id);return false;
        }
        last_now_=now;return true;
    }
    [[nodiscard]] bool stop(std::uint64_t id) noexcept
    {
        if(id!=epoch()||phase()==ReconnectPhase::stopped)return false;
        if(connection_.attempt()&&
            (connection_.attempt()!=transport_attempt_||!connection_.stop(transport_attempt_)))return false;
        transport_attempt_=0;return schedule_.stop(id);
    }
private:
    static std::optional<std::uint64_t> ticks(Time now) noexcept
    {
        if(now<Time{})return std::nullopt;
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
    }
    bool valid_time(Time now) const noexcept {return now>=last_now_&&ticks(now).has_value();}
    bool open(Time now,const ReconnectLaunch& launch) noexcept
    {
        const auto attempt=connection_.start(launch.endpoint,launch.length,launch.mode,
            launch.timestamp,now,launch.deadline,launch.clientinit);
        if(!attempt){
            // Invalid config/local open failures need explicit operator
            // handling; do not loop or silently retry another mode.
            transport_attempt_=0;(void)schedule_.stop(epoch());return false;
        }
        transport_attempt_=*attempt;return true;
    }
    Connection& connection_;
    ReconnectConfig config_;
    ReconnectSchedule schedule_;
    Time last_now_{};
    std::uint64_t transport_attempt_=0;
};
} // namespace mssv::ts
#endif
