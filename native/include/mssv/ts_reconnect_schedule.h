// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_RECONNECT_SCHEDULE_H
#define MSSV_TS_RECONNECT_SCHEDULE_H
#include <cstdint>
#include <limits>
#include <optional>

namespace mssv::ts {
enum class ReconnectReason { none,timeout,kick,ban,server_shutdown,error };
enum class ReconnectPhase { stopped,attempt,connected,waiting };
// The owner maps the configured managed strategies to a delay in ms,
// or nullopt when a strategy is disabled/exhausted. Called synchronously
// without exceptions or reentry; no implicit defaults or ban retry policy.
using ReconnectDelay=std::optional<std::uint64_t>(*)(void*,ReconnectReason,std::uint32_t) noexcept;
// Serialized timer state only; no threads, sleeps, sockets or DNS. The
// owner cancels/cleans old transport before claiming a new attempt, and
// only marks connected after authenticated session readiness. Epochs
// prevent stale failure/success callbacks from changing the current plan.
class ReconnectSchedule final {
public:
    [[nodiscard]] ReconnectPhase phase() const noexcept {return phase_;}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return epoch_;}
    [[nodiscard]] std::optional<std::uint64_t> deadline() const noexcept
    {return phase_==ReconnectPhase::waiting?std::optional<std::uint64_t>{deadline_}:std::nullopt;}
    [[nodiscard]] bool start(std::uint64_t epoch,std::uint64_t now) noexcept
    {
        if(phase_!=ReconnectPhase::stopped||epoch<=epoch_||!observe(now))return false;
        epoch_=epoch;phase_=ReconnectPhase::attempt;last_reason_.reset();index_=0;return true;
    }
    [[nodiscard]] bool connected(std::uint64_t epoch,std::uint64_t now) noexcept
    {
        if(epoch!=epoch_||phase_!=ReconnectPhase::attempt||!observe(now))return false;
        phase_=ReconnectPhase::connected;last_reason_.reset();index_=0;return true;
    }
    // Preserve managed reason-change reset and shutdown followed by
    // timeout using the shutdown strategy. A zero configured delay is
    // rebased to 1 ms to avoid an immediate retry loop in the reactor.
    [[nodiscard]] bool failed(std::uint64_t epoch,ReconnectReason reason,std::uint64_t now,
        ReconnectDelay delay,void* context) noexcept
    {
        if(epoch!=epoch_||(phase_!=ReconnectPhase::attempt&&phase_!=ReconnectPhase::connected)||
            !observe(now))return false;
        switch(reason){
        case ReconnectReason::none:phase_=ReconnectPhase::stopped;return true;
        case ReconnectReason::timeout:
        case ReconnectReason::kick:
        case ReconnectReason::ban:
        case ReconnectReason::server_shutdown:
        case ReconnectReason::error:break;
        default:phase_=ReconnectPhase::stopped;return true;
        }
        if(reason==ReconnectReason::timeout&&last_reason_==ReconnectReason::server_shutdown)
            reason=ReconnectReason::server_shutdown;
        if(last_reason_!=reason){last_reason_=reason;index_=0;}
        if(!delay||index_==std::numeric_limits<std::uint32_t>::max()){
            phase_=ReconnectPhase::stopped;return true;
        }
        const auto configured=delay(context,reason,index_);
        if(!configured){phase_=ReconnectPhase::stopped;return true;}
        const auto wait=*configured==0?std::uint64_t{1}:*configured;
        if(wait>std::numeric_limits<std::uint64_t>::max()-now){
            phase_=ReconnectPhase::stopped;return true;
        }
        ++index_;deadline_=now+wait;phase_=ReconnectPhase::waiting;return true;
    }
    // A due retry is consumed exactly once, with a strictly newer epoch.
    [[nodiscard]] bool claim(std::uint64_t new_epoch,std::uint64_t now) noexcept
    {
        if(phase_!=ReconnectPhase::waiting||new_epoch<=epoch_||!observe(now)||now<deadline_)
            return false;
        epoch_=new_epoch;phase_=ReconnectPhase::attempt;return true;
    }
    [[nodiscard]] bool stop(std::uint64_t epoch) noexcept
    {
        if(epoch!=epoch_||phase_==ReconnectPhase::stopped)return false;
        phase_=ReconnectPhase::stopped;return true;
    }
private:
    bool observe(std::uint64_t now) noexcept
    {
        if(now<last_now_)return false;
        last_now_=now;return true;
    }
    ReconnectPhase phase_=ReconnectPhase::stopped;
    std::optional<ReconnectReason> last_reason_;
    std::uint32_t index_=0;
    std::uint64_t epoch_=0,last_now_=0,deadline_=0;
};
} // namespace mssv::ts
#endif
