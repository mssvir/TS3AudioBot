// Licensed under the Open Software License v. 3.0.
#pragma once
#include <bit>
#include <cstdint>
#include <optional>
namespace mssv {
// Bounded port of the managed Galois LFSR. Playlist::MaxSongs is 1000.
// Deliberately retain the legacy zero-register behavior; callers must not
// assume a full cycle when explicitly restoring a zero register.
class PlaylistShuffle final {
public:
    static constexpr std::int32_t max_songs=1000;
    bool set_length(std::int32_t value) noexcept {
        if(value<0||value>max_songs)return false;
        dirty_|=length_!=value;length_=value;return true;
    }
    void set_seed(std::int32_t value) noexcept {dirty_|=seed_!=value;seed_=value;}
    [[nodiscard]] std::int32_t index() const noexcept {
        return length_?mod(wrap(static_cast<std::int64_t>(reg_)+seed_),length_):-1;
    }
    bool set_index(std::int32_t value) noexcept {
        if(!length_)return false;
        if(!recalc())return false;
        reg_=mod(wrap(static_cast<std::int64_t>(value)-seed_),length_);
        start_=reg_;return true;
    }
    // nullopt is invalid configuration, bool is the managed wrap indicator.
    [[nodiscard]] std::optional<bool> step(bool forward) noexcept {
        if(!length_)return false;
        if(!recalc())return {};
        for(int n=0;n<mask_length_;++n){
            if(forward)reg_=next(reg_,mask_);
            else{
                auto a=reg_<<1,b=((reg_^mask_)<<1)|1;
                if(a<mask_length_&&next(a,mask_)==reg_)reg_=a;
                else if(b<mask_length_&&next(b,mask_)==reg_)reg_=b;
                else return {};
            }
            if(reg_<=length_)return reg_==start_;
        }
        return {};
    }
private:
    static std::int32_t wrap(std::int64_t n) noexcept {
        return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(n));
    }
    static int mod(int n,int d) noexcept {auto r=n%d;return r<0?r+d:r;}
    static int next(int n,int mask) noexcept {return (n>>1)^((n&1)?mask:0);}
    static bool maximal(int mask,int end) noexcept {
        int field=1;
        for(int n=2;n<end;++n){field=next(field,mask);if(field==1)return false;}
        return true;
    }
    bool recalc() noexcept {
        if(!dirty_)return mask_length_!=0;
        if(!length_)return false;
        reg_=reg_%length_+1;
        const auto bits=std::bit_width(static_cast<unsigned>(length_));
        mask_length_=1<<bits;
        const int start=mask_length_/2;
        if(bits<=2){mask_=bits==1?1:3;dirty_=false;return true;}
        for(int i=0;i<start;++i){
            const int m=mod(wrap(static_cast<std::int64_t>(i)+seed_),start)+start;
            if(std::popcount(static_cast<unsigned>(m))%2==0&&maximal(m,mask_length_)){
                mask_=m;dirty_=false;return true;
            }
        }
        mask_length_=0;return false;
    }
    int reg_=1,mask_=0,mask_length_=0,seed_=0,length_=0,start_=0;
    bool dirty_=true;
};
}
