// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_INIT_STATE_H
#define MSSV_TS_INIT_STATE_H
#include "mssv/ts_init_payload.h"
#include <chrono>

namespace mssv::ts {
enum class InitPhase { idle, waiting_echo, waiting_challenge, solving,
    solution_ready, reply_ready, restart_requested, server_error, expired, failed };
enum class InitInput { accepted, ignored, restart, server_error, expired, failed };

// Client-side Init1 exchange only; never authenticates the server. Serialized
// owner supplies a monotonic time, fresh random word, peer-bound input and
// escaped clientinitiv command. No sockets, threads or automatic retries.
class InitState final {
public:
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    InitState()=default;
    ~InitState() noexcept;
    InitState(const InitState&)=delete;
    InitState& operator=(const InitState&)=delete;
    void reset() noexcept;
    [[nodiscard]] bool begin(std::uint32_t timestamp,std::uint32_t random_word,
        Time now,Time deadline) noexcept;
    [[nodiscard]] InitInput receive(std::span<const std::uint8_t> payload,Time now) noexcept;
    // Run away from the shared event loop. Each call retains solver bounds.
    [[nodiscard]] ChallengeProgress advance(std::size_t budget,Time now,
        std::stop_token stop={}) noexcept;
    [[nodiscard]] bool prepare_reply(std::span<const std::uint8_t> command,Time now) noexcept;
    [[nodiscard]] InitPhase phase() const noexcept {return phase_;}
    [[nodiscard]] std::optional<std::uint32_t> error_code() const noexcept {return error_;}
    // Borrowed exact payload for send/retransmit; valid only until next call
    // changing state. Owner must bound retransmissions and call check_time.
    [[nodiscard]] std::span<const std::uint8_t> outbound() const noexcept
    {return std::span{outbound_}.first(outbound_size_);}
    [[nodiscard]] bool time_valid(Time now) const noexcept
    {return now>=last_time_&&now<deadline_;}
    [[nodiscard]] bool check_time(Time now) noexcept;
private:
    void clear_work() noexcept;
    void finish(InitPhase phase) noexcept;
    InitPhase phase_=InitPhase::idle;
    Time deadline_{},last_time_{};
    std::optional<std::uint32_t> error_{};
    InitChallenge solver_;
    std::array<std::uint8_t,init_challenge_size> challenge_{};
    std::array<std::uint8_t,init_client_payload_limit> outbound_{};
    std::size_t outbound_size_=0;
};
} // namespace mssv::ts
#endif
