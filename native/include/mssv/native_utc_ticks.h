// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/token_expiry.h"
#include <ctime>

namespace mssv {
// .NET DateTime UTC ticks, with checked conversion before multiplication.
// Clock failure and out-of-range values are never interpreted as an
// unlimited token or as an epoch that would revive expired credentials.
constexpr std::optional<std::int64_t> unix_time_to_ticks(std::int64_t sec,
    std::int64_t nsec) noexcept {
    constexpr std::int64_t epoch=621355968000000000LL;
    constexpr std::int64_t scale=10000000;
    if(sec < -62135596800LL || sec > 253402300799LL ||
        nsec < 0 || nsec >= 1000000000LL)return {};
    const auto ticks=epoch+sec*scale+nsec/100;
    return TokenExpiry::valid(ticks)?std::optional<std::int64_t>{ticks}:std::nullopt;
}
inline std::optional<std::int64_t> utc_now_ticks() noexcept {
    timespec ts{};
    if(clock_gettime(CLOCK_REALTIME,&ts)!=0)return {};
    return unix_time_to_ticks(static_cast<std::int64_t>(ts.tv_sec),ts.tv_nsec);
}
}
