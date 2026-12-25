// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_init_state.h"
#include <openssl/crypto.h>

namespace mssv::ts {
namespace {
bool active(InitPhase phase) noexcept
{
    return phase==InitPhase::waiting_echo||phase==InitPhase::waiting_challenge||
        phase==InitPhase::solving||phase==InitPhase::solution_ready||phase==InitPhase::reply_ready;
}
}
InitState::~InitState() noexcept {reset();}
void InitState::clear_work() noexcept
{
    solver_.reset();challenge_.fill(0);
    OPENSSL_cleanse(outbound_.data(),outbound_.size());outbound_size_=0;
}
void InitState::finish(InitPhase phase) noexcept
{
    clear_work();phase_=phase;
}
void InitState::reset() noexcept
{
    finish(InitPhase::idle);error_.reset();deadline_={};last_time_={};
}
bool InitState::begin(std::uint32_t timestamp,std::uint32_t random_word,
    Time now,Time deadline) noexcept
{
    if(phase_!=InitPhase::idle||deadline<=now)return false;
    deadline_=deadline;last_time_=now;
    const auto first=build_init_step0(timestamp,random_word);
    std::copy(first.begin(),first.end(),outbound_.begin());outbound_size_=first.size();
    phase_=InitPhase::waiting_echo;return true;
}
bool InitState::check_time(Time now) noexcept
{
    if(!active(phase_))return false;
    if(now<last_time_){finish(InitPhase::failed);return false;}
    if(now>=deadline_){finish(InitPhase::expired);return false;}
    last_time_=now;return true;
}
InitInput InitState::receive(std::span<const std::uint8_t> payload,Time now) noexcept
{
    if(!active(phase_))return InitInput::ignored;
    if(!check_time(now))return phase_==InitPhase::expired?InitInput::expired:InitInput::failed;
    const auto packet=parse_init_server_payload(payload);
    if(!packet)return InitInput::ignored;
    // Only the two receive phases accept errors/restart. Never restart
    // expensive work automatically from an unauthenticated packet.
    if(phase_!=InitPhase::waiting_echo&&phase_!=InitPhase::waiting_challenge)
        return InitInput::ignored;
    if(packet->kind==InitServerKind::restart){
        finish(InitPhase::restart_requested);return InitInput::restart;
    }
    if(packet->kind==InitServerKind::error){
        error_=init_error_code(payload);finish(InitPhase::server_error);
        return InitInput::server_error;
    }
    if(phase_==InitPhase::waiting_echo&&packet->kind==InitServerKind::echo){
        const auto step=build_init_step2(payload);
        if(!step)return InitInput::ignored;
        // Echo the opaque managed cookie exactly. It is not proof of identity.
        std::copy(step->begin(),step->end(),outbound_.begin());outbound_size_=step->size();
        phase_=InitPhase::waiting_challenge;return InitInput::accepted;
    }
    if(phase_==InitPhase::waiting_challenge&&packet->kind==InitServerKind::challenge){
        const auto parsed=parse_init_challenge(payload);
        if(!parsed)return InitInput::ignored;
        if(!solver_.start(parsed->x,parsed->modulus,parsed->level)){
            finish(InitPhase::failed);return InitInput::failed;
        }
        std::copy(payload.begin(),payload.end(),challenge_.begin());
        OPENSSL_cleanse(outbound_.data(),outbound_.size());outbound_size_=0;
        phase_=solver_.status()==ChallengeStatus::complete?InitPhase::solution_ready:InitPhase::solving;
        return InitInput::accepted;
    }
    return InitInput::ignored;
}
ChallengeProgress InitState::advance(std::size_t budget,Time now,std::stop_token stop) noexcept
{
    if(phase_!=InitPhase::solving&&phase_!=InitPhase::solution_ready)
        return {ChallengeStatus::invalid,0,0};
    if(!check_time(now))return {ChallengeStatus::cancelled,0,0};
    if(phase_==InitPhase::solution_ready)return {ChallengeStatus::complete,0,0};
    const auto result=solver_.advance(budget,stop);
    if(result.status==ChallengeStatus::complete)phase_=InitPhase::solution_ready;
    else if(result.status==ChallengeStatus::crypto_error)finish(InitPhase::failed);
    return result;
}
bool InitState::prepare_reply(std::span<const std::uint8_t> command,Time now) noexcept
{
    if(phase_!=InitPhase::solution_ready||!check_time(now))return false;
    ChallengeInteger solution{};
    if(!solver_.solution(solution)){finish(InitPhase::failed);return false;}
    const auto size=build_init_step4(challenge_,solution,command,outbound_);
    if(!size)return false;
    outbound_size_=*size;solver_.reset();challenge_.fill(0);
    phase_=InitPhase::reply_ready;return true;
}
} // namespace mssv::ts
