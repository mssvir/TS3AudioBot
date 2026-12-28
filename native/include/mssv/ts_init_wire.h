// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_INIT_WIRE_H
#define MSSV_TS_INIT_WIRE_H
#include "mssv/ts_crypto.h"
#include "mssv/ts_init_state.h"

namespace mssv::ts {
// Serialized Init1 wire exchange. The owner uses the same connected UDP
// endpoint for every stage, supplies fresh randomness and runs the puzzle
// outside the shared event loop. Neither the cookie nor the fixed prefix
// authenticates the peer. Key negotiation and trust remain separate.
// Prepare and commit a whole datagram synchronously; do not retain output
// after a state transition. A blocked send never moves the retry deadline.
class InitWireExchange final {
public:
    using Time=InitState::Time;
    static constexpr auto retry_interval=std::chrono::seconds(1);
    [[nodiscard]] InitPhase phase() const noexcept {return state_.phase();}
    [[nodiscard]] std::optional<std::uint32_t> error_code() const noexcept
    {return state_.error_code();}
    void reset() noexcept
    {state_.reset();sent_=prepared_=false;deadline_={};retry_at_={};}
    [[nodiscard]] bool begin(std::uint32_t timestamp,std::uint32_t random_word,
        Time now,Time deadline) noexcept
    {
        if(!state_.begin(timestamp,random_word,now,deadline))return false;
        sent_=prepared_=false;deadline_=deadline;retry_at_=now;return true;
    }
    [[nodiscard]] bool check_time(Time now) noexcept
    {
        if(state_.check_time(now))return true;
        sent_=prepared_=false;return false;
    }
    [[nodiscard]] bool time_valid(Time now) const noexcept {return state_.time_valid(now);}
    [[nodiscard]] bool read_interest() const noexcept
    {return sent_&&(phase()==InitPhase::waiting_echo||phase()==InitPhase::waiting_challenge);}
    [[nodiscard]] bool write_interest(Time now) const noexcept
    {return now<deadline_&&!state_.outbound().empty()&&now>=retry_at_;}
    // Due sends use writable readiness; the hard deadline remains armed.
    [[nodiscard]] std::optional<Time> next_deadline(Time now) const noexcept
    {
        switch(phase()){
        case InitPhase::waiting_echo:case InitPhase::waiting_challenge:
        case InitPhase::solving:case InitPhase::solution_ready:case InitPhase::reply_ready:
            if(!state_.outbound().empty()&&now<retry_at_)return std::min(retry_at_,deadline_);
            return deadline_;
        default:return std::nullopt;
        }
    }
    [[nodiscard]] std::optional<std::size_t> prepare_datagram(Time now,
        std::span<std::uint8_t> raw) noexcept
    {
        prepared_=false;
        if(!check_time(now)||!write_interest(now))return std::nullopt;
        const auto size=seal_init1_packet(Direction::client_to_server,
            Header{101,0,Type::init1,static_cast<std::uint8_t>(Flag::unencrypted)},
            state_.outbound(),raw);
        prepared_=size.has_value();return size;
    }
    // Call only after transport acceptance of the just-prepared datagram.
    [[nodiscard]] bool commit_send(Time now) noexcept
    {
        if(!check_time(now)||!prepared_||!write_interest(now))return false;
        prepared_=false;sent_=true;
        const auto next=now>Time::max()-retry_interval?Time::max():now+retry_interval;
        retry_at_=std::min(next,deadline_);return true;
    }
    [[nodiscard]] InitInput receive(std::span<const std::uint8_t> raw,Time now) noexcept
    {
        if(!check_time(now))return phase()==InitPhase::expired?InitInput::expired:InitInput::failed;
        if(!sent_)return InitInput::ignored;
        const auto packet=open_init1_packet(Direction::server_to_client,raw);
        if(!packet||packet->header.packet_id!=101)return InitInput::ignored;
        const auto result=state_.receive(packet->payload,now);
        if(result!=InitInput::ignored){sent_=prepared_=false;retry_at_=now;}
        return result;
    }
    [[nodiscard]] ChallengeProgress advance(std::size_t budget,Time now,
        std::stop_token stop={}) noexcept
    {return state_.advance(budget,now,stop);}
    [[nodiscard]] bool prepare_reply(std::span<const std::uint8_t> command,Time now) noexcept
    {
        if(!state_.prepare_reply(command,now))return false;
        sent_=prepared_=false;retry_at_=now;return true;
    }
    // Wire acceptance only, not key establishment or session activation.
    [[nodiscard]] bool reply_sent() const noexcept
    {return phase()==InitPhase::reply_ready&&sent_;}
private:
    InitState state_;
    Time deadline_{},retry_at_{};
    bool sent_=false,prepared_=false;
};
} // namespace mssv::ts
#endif
