// Licensed under the Open Software License v. 3.0.
// Based on TSLib/Full/PacketHandler.cs UpdateRto and ResendPacket.
#ifndef MSSV_TS_RTT_H
#define MSSV_TS_RTT_H
#include "mssv/ts_packet.h"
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

// Legacy cleartext ping/pong payload handling. The caller must enforce
// endpoint, active session, cleartext prefix and rate policy before use.
// Neither the prefix nor an echoed packet ID authenticates the peer.
[[nodiscard]] inline std::optional<std::array<std::uint8_t,2>> make_pong_payload(
    const DatagramView& ping) noexcept
{
    if(ping.header.type!=Type::ping||
        ping.header.flags!=static_cast<std::uint8_t>(Flag::unencrypted)||
        !ping.payload.empty())return std::nullopt;
    return encode_ack(ping.header.packet_id);
}
struct UnauthenticatedPingRtt {std::uint64_t elapsed_us;};
// Diagnostic counts only. A superseded/expired probe has no matched echo
// within the tracked interval, not a proven dropped packet. Cleartext
// echoes can be forged, and these statistics cannot authorize a session.
struct PingProbeReceipt {
    std::uint64_t sent=0,matched=0,superseded=0,expired=0;
    std::optional<std::uint64_t> min_us,max_us;
    bool pending=false;
};
// One most-recent probe, no allocation. Call record_sent only after
// transport accepts a NEW ping. A newer sent ping replaces the old one.
// The echoed ID is only 16 bits; delayed/forged matches remain possible,
// particularly across rollover. Never use as authenticated activity or
// feed an authenticated RTO estimator implicitly. Reset on new session.
class PingProbe final {
public:
    void reset() noexcept {last_.reset();sent_us_=0;pending_=false;receipt_={};}
    [[nodiscard]] bool pending() const noexcept {return pending_;}
    [[nodiscard]] PingProbeReceipt receipt() const noexcept
    {
        auto out=receipt_;out.pending=pending_;return out;
    }
    [[nodiscard]] bool record_sent(Sequence sequence,std::uint64_t now_us) noexcept
    {
        if(last_&&(now_us<sent_us_||sequence.generation<last_->generation||
            (sequence.generation==last_->generation&&sequence.id<=last_->id)))return false;
        if(pending_)increment(receipt_.superseded);
        increment(receipt_.sent);
        last_=sequence;sent_us_=now_us;pending_=true;return true;
    }
    [[nodiscard]] std::optional<UnauthenticatedPingRtt> observe_pong(
        const DatagramView& pong,std::uint64_t now_us) noexcept
    {
        if(!pending_||!last_||now_us<sent_us_)return std::nullopt;
        const auto elapsed=now_us-sent_us_;
        if(elapsed>RttEstimator::max_sample_us){
            pending_=false;increment(receipt_.expired);return std::nullopt;
        }
        if(pong.header.type!=Type::pong||
            pong.header.flags!=static_cast<std::uint8_t>(Flag::unencrypted)||
            pong.payload.size()!=2||read_be16(pong.payload.data())!=last_->id)
            return std::nullopt;
        pending_=false;
        increment(receipt_.matched);
        if(!receipt_.min_us||elapsed<*receipt_.min_us)receipt_.min_us=elapsed;
        if(!receipt_.max_us||elapsed>*receipt_.max_us)receipt_.max_us=elapsed;
        return UnauthenticatedPingRtt{elapsed};
    }
private:
    static void increment(std::uint64_t& value) noexcept
    {if(value!=std::numeric_limits<std::uint64_t>::max())++value;}
    PingProbeReceipt receipt_{};
    std::optional<Sequence> last_;
    std::uint64_t sent_us_=0;
    bool pending_=false;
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
        initialized_=true;expired_=false;last_now_=last_message_=last_ping_=now;return true;
    }
    [[nodiscard]] std::optional<std::uint64_t> idle_deadline() const noexcept
    {
        if(!initialized_)return std::nullopt;
        return last_message_+idle_timeout_ms;
    }
    [[nodiscard]] std::optional<std::uint64_t> ping_deadline() const noexcept
    {
        if(!initialized_)return std::nullopt;
        return last_ping_+ping_interval_ms;
    }
    [[nodiscard]] bool authenticated_input(std::uint64_t now) noexcept
    {
        if(!observe(now)||check_expired(now))return false;
        last_message_=now;return true;
    }
    [[nodiscard]] Decision poll(std::uint64_t now,bool crypto_ready) noexcept
    {
        if(!observe(now))return {Action::invalid_time,std::nullopt};
        const auto expires=last_message_+idle_timeout_ms;
        if(check_expired(now))return {Action::timeout,expires};
        if(!crypto_ready)return {Action::wait,expires};
        const auto ping=last_ping_+ping_interval_ms;
        if(now>=ping)return {Action::ping,ping};
        return {Action::wait,std::min(ping,expires)};
    }
    // Call only after transport accepted a ping. Never create catch-up
    // bursts after suspension or reset a deadline on a blocked send.
    [[nodiscard]] bool ping_sent(std::uint64_t now) noexcept
    {
        if(!observe(now)||check_expired(now)||
            now-last_ping_<ping_interval_ms)return false;
        last_ping_=now;return true;
    }
private:
    // Once idle expiry is reached, even a late authenticated packet must
    // not resurrect this attempt. Reset only for a new session.
    bool check_expired(std::uint64_t now) noexcept
    {
        if(now-last_message_>=idle_timeout_ms)expired_=true;
        return expired_;
    }
    bool observe(std::uint64_t now) noexcept
    {
        if(!initialized_||now<last_now_||now>std::numeric_limits<std::uint64_t>::max()-idle_timeout_ms)
            return false;
        last_now_=now;return true;
    }
    bool initialized_=false,expired_=false;
    std::uint64_t last_now_=0,last_message_=0,last_ping_=0;
};
} // namespace mssv::ts
#endif
