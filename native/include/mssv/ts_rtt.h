// Licensed under the Open Software License v. 3.0.
// Based on TSLib/Full/PacketHandler.cs UpdateRto and ResendPacket.
#ifndef MSSV_TS_RTT_H
#define MSSV_TS_RTT_H
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace mssv::ts {
// Integer microsecond estimator. Preserve managed initial SRTT=1 s,
// alpha=1/8, beta=1/4 and deviation from the UPDATED SRTT. Integer
// truncation and the bounded sample policy need cross-runtime parity tests.
class RttEstimator final {
public:
    static constexpr std::uint64_t clock_resolution_us=100000;
    static constexpr std::uint64_t max_retry_interval_us=1000000;
    static constexpr std::uint64_t max_sample_us=30000000;
    [[nodiscard]] std::uint64_t smoothed_us() const noexcept {return srtt_;}
    [[nodiscard]] std::uint64_t variation_us() const noexcept {return variation_;}
    [[nodiscard]] std::uint64_t timeout_us() const noexcept {return rto_;}
    [[nodiscard]] bool sample(std::uint64_t elapsed_us) noexcept
    {
        if(elapsed_us>max_sample_us)return false;
        srtt_=(7*srtt_+elapsed_us)/8;
        const auto difference=elapsed_us>srtt_?elapsed_us-srtt_:srtt_-elapsed_us;
        variation_=(3*variation_+difference)/4;
        rto_=srtt_+std::max(clock_resolution_us,4*variation_);
        return true;
    }
    void backoff() noexcept
    {
        rto_=std::min(max_retry_interval_us,2*rto_);
    }
    void reset() noexcept {srtt_=rto_=max_retry_interval_us;variation_=0;}
private:
    std::uint64_t srtt_=max_retry_interval_us,variation_=0,rto_=max_retry_interval_us;
};

// Connection-level idle/keepalive timing. All times are monotonic
// milliseconds. Incoming activity must be authenticated by the caller.
// No socket sends or connection-state mutation outside this object.
class ConnectionClock final {
public:
    static constexpr std::uint64_t ping_interval_ms=1000;
    static constexpr std::uint64_t idle_timeout_ms=30000;
    enum class Action { wait,ping,timeout,invalid_time };
    struct Decision {Action action;std::optional<std::uint64_t> deadline_ms;};
    [[nodiscard]] bool reset(std::uint64_t now) noexcept
    {
        if(now>std::numeric_limits<std::uint64_t>::max()-idle_timeout_ms)return false;
        initialized_=true;last_now_=last_message_=last_ping_=now;return true;
    }
    [[nodiscard]] bool authenticated_input(std::uint64_t now) noexcept
    {
        if(!observe(now))return false;
        last_message_=now;return true;
    }
    [[nodiscard]] Decision poll(std::uint64_t now,bool crypto_ready) noexcept
    {
        if(!observe(now))return {Action::invalid_time,std::nullopt};
        const auto expires=last_message_+idle_timeout_ms;
        if(now>=expires)return {Action::timeout,expires};
        if(!crypto_ready)return {Action::wait,expires};
        const auto ping=last_ping_+ping_interval_ms;
        if(now>=ping)return {Action::ping,ping};
        return {Action::wait,std::min(ping,expires)};
    }
    // Call only after transport accepted a ping. Never create catch-up
    // bursts after suspension or reset a deadline on a blocked send.
    [[nodiscard]] bool ping_sent(std::uint64_t now) noexcept
    {
        if(!observe(now)||now-last_message_>=idle_timeout_ms||
            now-last_ping_<ping_interval_ms)return false;
        last_ping_=now;return true;
    }
private:
    bool observe(std::uint64_t now) noexcept
    {
        if(!initialized_||now<last_now_||now>std::numeric_limits<std::uint64_t>::max()-idle_timeout_ms)
            return false;
        last_now_=now;return true;
    }
    bool initialized_=false;
    std::uint64_t last_now_=0,last_message_=0,last_ping_=0;
};
} // namespace mssv::ts
#endif
