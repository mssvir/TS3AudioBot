// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_INIT_CHALLENGE_H
#define MSSV_TS_INIT_CHALLENGE_H
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>

namespace mssv::ts {
using ChallengeInteger=std::array<std::uint8_t,64>;
enum class ChallengeStatus { idle, pending, complete, cancelled, invalid, crypto_error };
struct ChallengeProgress {
    ChallengeStatus status=ChallengeStatus::idle;
    std::uint32_t remaining=0;
    std::size_t steps=0;
};
// Legacy Init1 puzzle x^(2^level) mod n, expressed as resumable squaring.
// No socket, automatic retry or background work. Serialized owner only;
// execute outside the shared event loop and impose an overall deadline.
class InitChallenge final {
public:
    static constexpr std::uint32_t max_level=1000000;
    static constexpr std::size_t max_steps_per_call=4096;
    InitChallenge()=default;
    InitChallenge(const InitChallenge&)=delete;
    InitChallenge& operator=(const InitChallenge&)=delete;
    void reset() noexcept;
    // Fixed-width unsigned big-endian operands; reject zero modulus or
    // out-of-range signed level. Accept modulus 1 as in managed dummy puzzle.
    [[nodiscard]] bool start(std::span<const std::uint8_t,64> x,
        std::span<const std::uint8_t,64> n,std::int32_t level) noexcept;
    [[nodiscard]] ChallengeProgress advance(std::size_t budget,std::stop_token stop={}) noexcept;
    [[nodiscard]] ChallengeStatus status() const noexcept {return status_;}
    // Only completed results can be copied, already padded to 64 bytes.
    [[nodiscard]] bool solution(ChallengeInteger& out) const noexcept;
private:
    ChallengeInteger modulus_{},value_{};
    std::uint32_t remaining_=0;
    ChallengeStatus status_=ChallengeStatus::idle;
};
} // namespace mssv::ts
#endif
