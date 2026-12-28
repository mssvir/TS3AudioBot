// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_VOICE_DELIVERY_WINDOW_H
#define MSSV_TS_VOICE_DELIVERY_WINDOW_H
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace mssv::ts {
// Independent receiver accounting for a bounded, externally agreed
// contiguous window of sender-accepted voice IDs in ONE stream and epoch.
// A missing ID is a delivery deficit, not necessarily a network drop.
// Do not use the planned count of an interrupted stream as sent count.
// Caller validates the source, epoch, packet format and window boundaries;
// this does not authenticate packets, alter routing or authorize playback.
// No audio, identity, or packet content retained. No allocation.
template<std::size_t Capacity=4096>
class VoiceDeliveryWindow final {
    static_assert(Capacity>0&&Capacity<=32768);
public:
    enum class Input { unique, reordered, duplicate, outside, inactive };
    struct Receipt {
        std::size_t expected=0,unique=0,missing=0;
        std::uint64_t reordered=0,duplicates=0,outside=0;
    };
    [[nodiscard]] bool begin(std::uint16_t first,std::size_t expected) noexcept
    {
        if(active_||expected==0||expected>Capacity)return false;
        first_=first;expected_=expected;active_=true;return true;
    }
    [[nodiscard]] Input observe(std::uint16_t id) noexcept
    {
        if(!active_)return Input::inactive;
        const auto offset=static_cast<std::uint16_t>(id-first_);
        if(offset>=expected_){increment(outside_);return Input::outside;}
        if(seen_.test(offset)){increment(duplicates_);return Input::duplicate;}
        const bool reordered=unique_!=0&&offset<highest_;
        seen_.set(offset);++unique_;
        if(reordered)increment(reordered_);
        else highest_=offset;
        return reordered?Input::reordered:Input::unique;
    }
    [[nodiscard]] Receipt receipt() const noexcept
    {return {expected_,unique_,expected_-unique_,reordered_,duplicates_,outside_};}
    void reset() noexcept
    {
        seen_.reset();first_=0;expected_=unique_=highest_=0;
        reordered_=duplicates_=outside_=0;active_=false;
    }
private:
    static void increment(std::uint64_t& n) noexcept
    {if(n!=std::numeric_limits<std::uint64_t>::max())++n;}
    std::bitset<Capacity> seen_{};
    std::uint16_t first_=0;
    std::size_t expected_=0,unique_=0,highest_=0;
    std::uint64_t reordered_=0,duplicates_=0,outside_=0;
    bool active_=false;
};
} // namespace mssv::ts
#endif
