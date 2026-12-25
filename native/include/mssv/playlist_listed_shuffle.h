// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <cstdint>
namespace mssv {
// Seeded System.Random compatibility algorithm used by .NET 6's Random(int).
// Independent of the default LFSR; no allocation or implementation-defined RNG.
class LegacySeededRandom final {
    static constexpr std::int64_t big=2147483647;
    std::array<std::int64_t,56> s_{};
    static constexpr std::int64_t wrap(std::int64_t n)noexcept{
        return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(n));
    }
    int a_=0,b_=21;
public:
    explicit LegacySeededRandom(std::int32_t seed) noexcept {
        const auto magnitude=seed==std::numeric_limits<std::int32_t>::min()?big:(seed<0?-static_cast<std::int64_t>(seed):seed);
        auto mj=161803398-magnitude;
        s_[55]=mj;
        std::int64_t mk=1;
        for(int i=1;i<55;++i){
            const int ii=(21*i)%55;
            s_[ii]=mk;mk=wrap(mj-mk);if(mk<0)mk+=big;mj=s_[ii];
        }
        for(int k=1;k<5;++k)
            for(int i=1;i<56;++i){
                s_[i]=wrap(s_[i]-s_[1+(i+30)%55]);
                if(s_[i]<0)s_[i]+=big;
            }
    }
    [[nodiscard]] std::int32_t next() noexcept {
        if(++a_>=56)a_=1;
        if(++b_>=56)b_=1;
        auto n=wrap(s_[a_]-s_[b_]);
        if(n==big)--n;
        if(n<0)n+=big;
        s_[a_]=n;
        return static_cast<std::int32_t>(n);
    }
};
// Legacy stable OrderBy(Random.Next()) is reproduced with key/index sorting.
// Positive lengths are capped at the existing Playlist::MaxSongs.
class ListedShuffle final {
    struct Entry {std::int32_t key,item;};
    std::array<Entry,1000> entries_{};
    std::int32_t seed_=0,length_=0,position_=0;
    bool dirty_=true;
    void recalc() noexcept {
        if(!dirty_)return;
        dirty_=false;
        if(length_<=0)return;
        LegacySeededRandom rng(seed_);
        for(int i=0;i<length_;++i)entries_[i]={rng.next(),i};
        std::sort(entries_.begin(),entries_.begin()+length_,[](const Entry& a,const Entry& b){
            return a.key<b.key||(a.key==b.key&&a.item<b.item);
        });
        position_%=length_;
    }
public:
    [[nodiscard]] bool set_length(std::int32_t length) noexcept {
        if(length>1000)return false;
        dirty_|=length_!=length;length_=length;return true;
    }
    void set_seed(std::int32_t seed) noexcept {dirty_|=seed_!=seed;seed_=seed;}
    [[nodiscard]] std::int32_t length()const noexcept{return length_;}
    [[nodiscard]] std::int32_t seed()const noexcept{return seed_;}
    [[nodiscard]] std::int32_t index() noexcept {
        if(length_<=0)return -1;
        recalc();return entries_[position_].item;
    }
    void set_index(std::int32_t value) noexcept {
        if(length_<=0)return;
        recalc();value%=length_;if(value<0)value+=length_;
        for(int i=0;i<length_;++i)if(entries_[i].item==value){position_=i;return;}
    }
    [[nodiscard]] bool step(bool forward) noexcept {
        if(length_<=0)return false;
        recalc();
        position_=forward?(position_+1)%length_:(position_+length_-1)%length_;
        return forward?position_==0:position_==length_-1;
    }
};
}
