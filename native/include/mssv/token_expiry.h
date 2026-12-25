// Licensed under the Open Software License v. 3.0.
#pragma once
#include <cstdint>
#include <limits>
#include <optional>
namespace mssv {
// UTC .NET DateTime tick compatibility at the native persistence boundary.
// No token parsing, entropy, authentication or database writes are performed.
// Timezone conversion belongs to the importer; invalid ticks fail closed.
struct TokenExpiry final {
    static constexpr std::int64_t max_tick = 3155378975999999999LL;
    static constexpr bool valid(std::int64_t ticks) noexcept {return ticks>=0 && ticks<=max_tick;}
    static constexpr std::optional<std::int64_t> add(std::int64_t now,std::int64_t delta) noexcept {
        if (!valid(now)) return std::nullopt;
        if (delta==std::numeric_limits<std::int64_t>::max()) return max_tick;
        if (delta==std::numeric_limits<std::int64_t>::min()) return 0;
        if (now==max_tick) return max_tick;
        if (delta>max_tick-now) return max_tick;
        if (delta< -now) return 0;
        return now+delta;
    }
    static constexpr bool active(std::int64_t now,std::int64_t expiry) noexcept {
        return valid(now)&&valid(expiry)&&now<=expiry;
    }
};
}
