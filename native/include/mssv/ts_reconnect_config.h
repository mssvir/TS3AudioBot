// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_RECONNECT_CONFIG_H
#define MSSV_TS_RECONNECT_CONFIG_H
#include "mssv/ts_reconnect_schedule.h"
#include <array>
#include <charconv>
#include <span>
#include <string_view>

namespace mssv::ts {
// Strict simple managed duration subset: d,h,m,s,ms in descending
// order. No decimal seconds, digital/XML durations or whitespace.
// Limit each configured delay to 30 days; empty tokens are rejected.
inline constexpr std::uint64_t reconnect_delay_limit_ms=30ull*24*60*60*1000;
[[nodiscard]] inline std::optional<std::uint64_t> parse_reconnect_delay(
    std::string_view text) noexcept
{
    if(text.empty()||text.size()>64)return std::nullopt;
    constexpr std::array<std::uint64_t,5> scale{86400000,3600000,60000,1000,1};
    std::uint64_t total=0;
    std::size_t next=0;
    while(!text.empty()){
        std::size_t n=0;
        while(n<text.size()&&text[n]>='0'&&text[n]<='9')++n;
        if(!n||n==text.size())return std::nullopt;
        std::uint64_t value=0;
        const auto result=std::from_chars(text.data(),text.data()+n,value);
        if(result.ec!=std::errc{})return std::nullopt;
        text.remove_prefix(n);
        std::size_t unit;
        if(text.starts_with("ms")){unit=4;text.remove_prefix(2);}
        else{
            switch(text.front()){
            case 'd':unit=0;break;case 'h':unit=1;break;
            case 'm':unit=2;break;case 's':unit=3;break;
            default:return std::nullopt;
            }
            text.remove_prefix(1);
        }
        if(unit<next||value>(reconnect_delay_limit_ms-total)/scale[unit])return std::nullopt;
        next=unit+1;total+=value*scale[unit];
    }
    return total;
}
// Value-level configuration adapter for ConfReconnect; no TOML parser.
// Managed GetValueAsTime repeats the final delay even without an explicit
// repeat marker. Preserve this actual behavior, not the apparent intent.
// Empty arrays disable retries; repeat alone is invalid. No borrowed text.
class ReconnectConfig final {
public:
    static constexpr std::size_t capacity=32;
    ReconnectConfig() noexcept
    {
        constexpr std::array<std::string_view,8> timeout{"1s","2s","5s","10s","30s","1m","5m","repeat last"};
        constexpr std::array<std::string_view,2> error{"30s","repeat last"};
        constexpr std::array<std::string_view,1> shutdown{"5m"};
        (void)set(ReconnectReason::timeout,timeout);
        (void)set(ReconnectReason::error,error);
        (void)set(ReconnectReason::server_shutdown,shutdown);
    }
    [[nodiscard]] bool set(ReconnectReason reason,std::span<const std::string_view> values) noexcept
    {
        const auto i=index(reason);
        if(!i||values.size()>capacity+1)return false;
        if(!values.empty()&&(values.back()=="repeat"||values.back()=="repeat last")){
            values=values.first(values.size()-1);
            if(values.empty())return false;
        }
        if(values.size()>capacity)return false;
        Strategy next{};
        for(const auto value:values){
            const auto delay=parse_reconnect_delay(value);
            if(!delay)return false;
            next.delays[next.count++]=*delay;
        }
        strategies_[*i]=next;return true;
    }
    [[nodiscard]] std::optional<std::uint64_t> delay(ReconnectReason reason,
        std::uint32_t attempt) const noexcept
    {
        const auto i=index(reason);
        if(!i)return std::nullopt;
        const auto& s=strategies_[*i];
        if(!s.count)return std::nullopt;
        return s.delays[attempt<s.count?attempt:s.count-1];
    }
    static std::optional<std::uint64_t> lookup(void* context,ReconnectReason reason,
        std::uint32_t attempt) noexcept
    {
        return context?static_cast<const ReconnectConfig*>(context)->delay(reason,attempt):std::nullopt;
    }
private:
    struct Strategy {std::array<std::uint64_t,capacity> delays{};std::size_t count=0;};
    static constexpr std::optional<std::size_t> index(ReconnectReason reason) noexcept
    {
        switch(reason){
        case ReconnectReason::timeout:return 0;
        case ReconnectReason::kick:return 1;
        case ReconnectReason::ban:return 2;
        case ReconnectReason::server_shutdown:return 3;
        case ReconnectReason::error:return 4;
        default:return std::nullopt;
        }
    }
    std::array<Strategy,5> strategies_{};
};
} // namespace mssv::ts
#endif
