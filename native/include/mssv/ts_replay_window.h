// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_REPLAY_WINDOW_H
#define MSSV_TS_REPLAY_WINDOW_H
#include "mssv/ts_packet.h"
#include <bitset>

namespace mssv::ts {
// One lane for one direction/type under one authenticated session key.
// Not a replacement for the reliable command reorder queue. This tracks
// already authenticated sequence numbers only; never commit on parsing,
// public bootstrap EAX, or legacy cleartext prefix verification.
template<std::size_t Width=128>
class AuthenticatedReplayWindow final {
    static_assert(Width>0&&Width<=32768);
public:
    enum class Status { fresh, duplicate, too_old };
    [[nodiscard]] Status classify(Sequence seq) const noexcept
    {
        const auto value=absolute(seq);
        if(!initialized_||value>highest_)return Status::fresh;
        const auto distance=highest_-value;
        if(distance>=Width)return Status::too_old;
        return seen_[static_cast<std::size_t>(distance)]?Status::duplicate:Status::fresh;
    }
    // Must run only after successful session EAX authentication and
    // external generation/phase validation. Caller serializes access.
    [[nodiscard]] Status commit_authenticated(Sequence seq) noexcept
    {
        const auto result=classify(seq);
        if(result!=Status::fresh)return result;
        const auto value=absolute(seq);
        if(!initialized_){
            initialized_=true;highest_=value;seen_.reset();seen_.set(0);
        }else if(value>highest_){
            const auto delta=value-highest_;
            if(delta>=Width)seen_.reset();
            else seen_<<=static_cast<std::size_t>(delta);
            highest_=value;seen_.set(0);
        }else{
            seen_.set(static_cast<std::size_t>(highest_-value));
        }
        return result;
    }
    [[nodiscard]] std::optional<Sequence> highest() const noexcept
    {
        if(!initialized_)return std::nullopt;
        return Sequence{static_cast<std::uint16_t>(highest_&0xffffu),
            static_cast<std::uint32_t>(highest_>>16)};
    }
    // Only on session teardown or authenticated rekey, never on a packet.
    void reset() noexcept {initialized_=false;highest_=0;seen_.reset();}
private:
    static constexpr std::uint64_t absolute(Sequence seq) noexcept
    {
        return (static_cast<std::uint64_t>(seq.generation)<<16)|seq.id;
    }
    bool initialized_=false;
    std::uint64_t highest_=0;
    std::bitset<Width> seen_{};
};
} // namespace mssv::ts
#endif
