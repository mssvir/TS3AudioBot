// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_CLIENT_MIXER_H
#define MSSV_PCM_CLIENT_MIXER_H
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace mssv {
// Serialized passive stereo LE16 mixer, modeled on ClientMixdown and
// PassiveMergePipe. One bounded ring per sender; no per-call allocation.
// Whole-frame admission, no silent truncation/eviction. Owner supplies
// audio ordering, playout cadence and sender departure/idle cleanup.
template<std::size_t Senders=8,std::size_t Frames=8192>
class PcmClientMixer final {
    static_assert(Senders>0&&Senders<=256&&Frames>0&&Frames<=8192);
public:
    enum class Input { accepted,invalid,capacity,full };
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    // Remaining complete stereo frames for an existing or admissible
    // sender. No slot is reserved by this read-only query.
    [[nodiscard]] std::optional<std::size_t> remaining_frames(std::uint16_t sender) const noexcept
    {
        if(!sender)return std::nullopt;
        for(const auto& s:slots_)if(s.sender==sender)return Frames-s.used;
        if(count_<Senders)return Frames;
        return std::nullopt;
    }
    [[nodiscard]] Input push(std::uint16_t sender,std::span<const std::uint8_t> pcm) noexcept
    {
        if(!sender||pcm.empty()||pcm.size()%4||pcm.size()/4>Frames)return Input::invalid;
        Slot* slot=nullptr;Slot* free=nullptr;
        for(auto& s:slots_){
            if(s.sender==sender){slot=&s;break;}
            if(!s.sender&&!free)free=&s;
        }
        if(!slot&&!free)return Input::capacity;
        if(!slot)slot=free;
        const auto frames=pcm.size()/4;
        if(frames>Frames-slot->used)return Input::full;
        if(!slot->sender){slot->sender=sender;++count_;}
        for(std::size_t i=0;i<frames;++i){
            auto& target=slot->ring[(slot->head+slot->used+i)%Frames];
            target={load(pcm.data()+4*i),load(pcm.data()+4*i+2)};
        }
        slot->used+=frames;return Input::accepted;
    }
    // Return bytes produced (maximum available across senders).
    // Mix in int32 and saturate ONCE after summing all inputs. Missing
    // samples are silence; bytes beyond returned size stay untouched.
    [[nodiscard]] std::optional<std::size_t> pull(std::span<std::uint8_t> pcm) noexcept
    {
        if(pcm.size()%4||pcm.size()/4>Frames)return std::nullopt;
        std::size_t available=0;
        for(const auto& s:slots_)available=std::max(available,s.used);
        const auto frames=std::min(available,pcm.size()/4);
        for(std::size_t i=0;i<frames;++i){
            std::int32_t left=0,right=0;
            for(const auto& s:slots_)if(i<s.used){
                const auto& sample=s.ring[(s.head+i)%Frames];
                left+=sample[0];right+=sample[1];
            }
            store(pcm.data()+i*4,left);store(pcm.data()+i*4+2,right);
        }
        for(auto& s:slots_){
            const auto used=std::min(frames,s.used);
            s.head=(s.head+used)%Frames;s.used-=used;
        }
        return frames*4;
    }
    [[nodiscard]] bool remove(std::uint16_t sender) noexcept
    {
        if(!sender)return false;
        for(auto& s:slots_)if(s.sender==sender){
            s.sender=0;s.head=0;s.used=0;--count_;return true;
        }
        return false;
    }
    // PCM is logically discarded, not securely erased. Owner may choose
    // a separate protected storage policy for sensitive audio.
    void reset() noexcept
    {
        for(auto& s:slots_){s.sender=0;s.head=0;s.used=0;}count_=0;
    }
private:
    static std::int16_t load(const std::uint8_t* p) noexcept
    {
        const auto bits=static_cast<std::int32_t>(p[0])|(static_cast<std::int32_t>(p[1])<<8);
        return static_cast<std::int16_t>(bits>=32768?bits-65536:bits);
    }
    static void store(std::uint8_t* p,std::int32_t value) noexcept
    {
        const auto bits=static_cast<std::uint16_t>(std::clamp(value,std::int32_t{-32768},std::int32_t{32767}));
        p[0]=static_cast<std::uint8_t>(bits);p[1]=static_cast<std::uint8_t>(bits>>8);
    }
    struct Slot {
        std::uint16_t sender=0;
        std::size_t head=0,used=0;
        std::array<std::array<std::int16_t,2>,Frames> ring{};
    };
    std::array<Slot,Senders> slots_{};
    std::size_t count_=0;
};
} // namespace mssv
#endif
