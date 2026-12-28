// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_init_challenge.h"
#include <openssl/bn.h>
#include <algorithm>
#include <memory>

namespace mssv::ts {
namespace {
using Number=std::unique_ptr<BIGNUM,decltype(&BN_free)>;
using Context=std::unique_ptr<BN_CTX,decltype(&BN_CTX_free)>;
Number number(std::span<const std::uint8_t,64> bytes) noexcept
{
    return Number(BN_bin2bn(bytes.data(),static_cast<int>(bytes.size()),nullptr),BN_free);
}
bool write(const BIGNUM* value,ChallengeInteger& out) noexcept
{
    return BN_bn2binpad(value,out.data(),static_cast<int>(out.size()))==static_cast<int>(out.size());
}
}
void InitChallenge::reset() noexcept
{
    modulus_.fill(0);value_.fill(0);remaining_=0;status_=ChallengeStatus::idle;
}
bool InitChallenge::start(std::span<const std::uint8_t,64> x,
    std::span<const std::uint8_t,64> n,std::int32_t level) noexcept
{
    reset();
    if(level<0||static_cast<std::uint32_t>(level)>max_level||
        std::all_of(n.begin(),n.end(),[](auto b){return b==0;})){
        status_=ChallengeStatus::invalid;return false;
    }
    const auto base=number(x);const auto modulus=number(n);
    Number reduced(BN_new(),BN_free);Context ctx(BN_CTX_new(),BN_CTX_free);
    if(!base||!modulus||!reduced||!ctx||
        BN_nnmod(reduced.get(),base.get(),modulus.get(),ctx.get())!=1||
        !write(reduced.get(),value_)){
        reset();status_=ChallengeStatus::crypto_error;return false;
    }
    std::copy(n.begin(),n.end(),modulus_.begin());
    remaining_=static_cast<std::uint32_t>(level);
    status_=remaining_?ChallengeStatus::pending:ChallengeStatus::complete;
    return true;
}
ChallengeProgress InitChallenge::advance(std::size_t budget,std::stop_token stop) noexcept
{
    if(status_!=ChallengeStatus::pending)return {status_,remaining_,0};
    if(budget>max_steps_per_call)return {ChallengeStatus::invalid,remaining_,0};
    if(stop.stop_requested())return {ChallengeStatus::cancelled,remaining_,0};
    if(budget==0)return {status_,remaining_,0};
    const auto modulus=number(modulus_);auto current=number(value_);
    Number next(BN_new(),BN_free);Context ctx(BN_CTX_new(),BN_CTX_free);
    if(!modulus||!current||!next||!ctx){
        reset();status_=ChallengeStatus::crypto_error;return {status_,0,0};
    }
    std::size_t steps=0;
    while(steps<budget&&remaining_!=0&&!stop.stop_requested()){
        if(BN_mod_sqr(next.get(),current.get(),modulus.get(),ctx.get())!=1){
            reset();status_=ChallengeStatus::crypto_error;return {status_,0,steps};
        }
        current.swap(next);--remaining_;++steps;
    }
    if(!write(current.get(),value_)){
        reset();status_=ChallengeStatus::crypto_error;return {status_,0,steps};
    }
    if(remaining_==0)status_=ChallengeStatus::complete;
    return {status_==ChallengeStatus::pending&&stop.stop_requested()?ChallengeStatus::cancelled:status_,
        remaining_,steps};
}
bool InitChallenge::solution(ChallengeInteger& out) const noexcept
{
    out.fill(0);
    if(status_!=ChallengeStatus::complete)return false;
    out=value_;return true;
}
} // namespace mssv::ts
