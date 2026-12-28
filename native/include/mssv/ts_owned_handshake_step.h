// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_OWNED_HANDSHAKE_STEP_H
#define MSSV_TS_OWNED_HANDSHAKE_STEP_H
#include "mssv/ts_udp_command_driver.h"

namespace mssv::ts {
enum class OwnedHandshakeStep { stale,invalid,waiting,progress,needs_work,activated,failed };

// Serialized single-action dispatcher. The owner captures the attempt
// with each readiness/work item, recomputes the plan after each action,
// and supplies fresh monotonic time. No polling loops, threads, sleeps,
// persistent scratch buffers, implicit reconnect or downgrade.
template<std::size_t SendCapacity,std::size_t AckCapacity>
[[nodiscard]] OwnedHandshakeStep service_owned_handshake_io(
    UdpCommandDriver<SendCapacity,AckCapacity>& driver,std::uint64_t attempt,
    InitState::Time now,bool readable,bool writable,
    std::span<std::uint8_t> raw,std::span<std::uint8_t> scratch) noexcept
{
    using R=OwnedHandshakeStep;using P=UdpOwnedPhase;using S=UdpSocket::State;
    if(!attempt||attempt!=driver.attempt())return R::stale;
    const auto plan=driver.owned_bootstrap_plan(attempt,now);
    if(!plan)return R::invalid;
    if(plan->phase==P::expired){(void)driver.close_bootstrap(attempt);return R::failed;}
    const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const auto poll_result=[](ReliablePoll p){
        if(p==ReliablePoll::failed)return R::failed;
        return p==ReliablePoll::sent?R::progress:R::waiting;
    };
    const auto input_result=[](UdpNegotiationInput input){
        switch(input){
        case UdpNegotiationInput::stale:return R::stale;
        case UdpNegotiationInput::invalid:return R::invalid;
        case UdpNegotiationInput::would_block:return R::waiting;
        case UdpNegotiationInput::failed:return R::failed;
        default:return R::progress;
        }
    };
    if(plan->phase==P::init1){
        if(!driver.check_init_time(attempt,now))return R::failed;
        if(readable&&plan->read_interest){
            if(raw.size()<receive_buffer_limit)return R::invalid;
            const auto result=driver.receive_init_one(attempt,now,raw);
            if(driver.attempt()!=attempt)return R::failed;
            return result.transport==S::would_block?R::waiting:R::progress;
        }
        if(writable&&plan->write_interest)return poll_result(driver.poll_init_send(attempt,now));
        return R::waiting;
    }
    if(plan->phase==P::solve||plan->phase==P::identity_reply||plan->phase==P::finish_init){
        return driver.check_init_time(attempt,now)?R::needs_work:R::failed;
    }
    if(ms<0){(void)driver.close_bootstrap(attempt);return R::failed;}
    const auto ticks=static_cast<std::uint64_t>(ms);
    if(!driver.check_owned_handshake(attempt,ticks))return R::failed;
    switch(plan->phase){
    case P::negotiation:
        if(readable&&plan->read_interest)
            return input_result(driver.receive_owned_negotiation(attempt,ticks,raw,scratch));
        if(writable&&plan->write_interest)return poll_result(driver.poll_owned_init_retry(attempt,now));
        return R::waiting;
    case P::initial_ack:
        if(writable&&plan->write_interest)return poll_result(driver.poll_initial_ack(attempt,ticks));
        if(readable&&plan->read_interest)return input_result(driver.receive_initial_retry(attempt,ticks,raw));
        return R::waiting;
    case P::clientek:
        if(readable&&plan->read_interest)return input_result(driver.receive_clientek_ack(attempt,ticks,raw));
        if(writable&&plan->write_interest)return poll_result(driver.poll_clientek(attempt,ticks));
        return R::waiting;
    case P::prepare_keys:case P::activate:return R::needs_work;
    default:return R::invalid;
    }
}

// One explicitly scheduled owner-work step, not a network callback.
// Identity and pin must be independently configured and retained by the
// owner. A worker must have exclusive access to this driver for the call.
// Cancellation closes only the current attempt, never a replacement.
template<std::size_t SendCapacity,std::size_t AckCapacity>
[[nodiscard]] OwnedHandshakeStep service_owned_handshake_work(
    UdpCommandDriver<SendCapacity,AckCapacity>& driver,std::uint64_t attempt,
    InitState::Time now,const Identity& identity,const PublicPoint& pin,
    std::uint64_t unix_seconds,std::string_view clientinit,
    std::size_t puzzle_budget,std::stop_token stop={}) noexcept
{
    using R=OwnedHandshakeStep;using P=UdpOwnedPhase;
    if(!attempt||attempt!=driver.attempt())return R::stale;
    const auto plan=driver.owned_bootstrap_plan(attempt,now);
    if(!plan)return R::invalid;
    const auto fail=[&](){(void)driver.close_bootstrap(attempt);return R::failed;};
    if(plan->phase==P::expired||stop.stop_requested())return fail();
    switch(plan->phase){
    case P::solve:{
        if(!puzzle_budget||puzzle_budget>InitChallenge::max_steps_per_call)return R::invalid;
        const auto result=driver.advance_init(attempt,puzzle_budget,now,stop);
        return result.status==ChallengeStatus::pending||result.status==ChallengeStatus::complete?
            R::progress:fail();
    }
    case P::identity_reply:
        return driver.prepare_identity_reply(attempt,identity,now)?R::progress:fail();
    case P::finish_init:
        return driver.finish_init(attempt,now)?R::progress:fail();
    case P::prepare_keys:case P::activate:{
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        if(ms<0)return fail();
        const auto ticks=static_cast<std::uint64_t>(ms);
        if(plan->phase==P::prepare_keys)
            return driver.prepare_owned_negotiation(attempt,ticks,identity,pin,unix_seconds)?
                R::progress:fail();
        const auto deadline=driver.owned_handshake_deadline(attempt);
        if(!deadline)return fail();
        return driver.activate_prepared(attempt,ticks,*deadline,clientinit)?R::activated:fail();
    }
    default:return R::waiting;
    }
}
} // namespace mssv::ts
#endif
