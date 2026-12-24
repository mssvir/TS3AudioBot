// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_VOICE_MIX_SESSION_H
#define MSSV_TS_VOICE_MIX_SESSION_H
#include "mssv/ts_voice_decoder_pool.h"
#include "mssv/pcm_client_mixer.h"
#include "mssv/pcm_managed_mixdown.h"
#include <type_traits>

namespace mssv::ts {
enum class VoiceMixInput { queued,stale_epoch,invalid,unsupported,capacity,codec_error,overflow,partial };
// Compose decoder and mixer lifetime under one serialized session.
// Input MUST already have passed the owner's endpoint, sender, phase,
// rate and sequence policy. No network authentication, jitter alignment,
// recording or background work. Caller drives pull/expiry and consumes
// PCM synchronously. Decoder and ring capacity share the same sender cap.
template<std::size_t Senders=8,std::size_t Frames=8192,bool ManagedPolicy=false>
class VoiceMixSession final {
    static_assert(Frames>=MSSV_OPUS_DECODE_MAX_FRAMES);
    static_assert(!ManagedPolicy||Frames==PcmManagedMixdown<Senders>::sender_bytes/4);
    using Mixer=std::conditional_t<ManagedPolicy,PcmManagedMixdown<Senders>,PcmClientMixer<Senders,Frames>>;
public:
    [[nodiscard]] bool begin(std::uint64_t epoch) noexcept
    {
        if(active_||!decoders_.begin(epoch))return false;
        epoch_=epoch;active_=true;last_now_=0;return true;
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!active_||epoch!=epoch_||!decoders_.close(epoch))return false;
        mixer_.reset();slots_={};active_=false;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return mixer_.size();}
    [[nodiscard]] VoiceMixInput push(std::uint64_t epoch,const IncomingVoiceView& voice,
        std::uint64_t now,std::span<std::uint8_t> scratch) noexcept
    {
        using R=VoiceMixInput;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(!voice.sender_id||now<last_now_||scratch.size()<MSSV_OPUS_DECODE_PCM_CAPACITY)
            return R::invalid;
        if(voice.codec!=VoiceCodec::opus_voice&&voice.codec!=VoiceCodec::opus_music)
            return R::unsupported;
        last_now_=now;
        Slot* slot=nullptr;Slot* free=nullptr;
        for(auto& s:slots_){
            if(s.sender==voice.sender_id){slot=&s;break;}
            if(!s.sender&&!free)free=&s;
        }
        if(!slot&&!free)return R::capacity;
        const auto decoded=decoders_.decode(epoch,voice,now,scratch);
        switch(decoded.status){
        case VoiceDecodeStatus::decoded:break;
        case VoiceDecodeStatus::invalid:return R::invalid;
        case VoiceDecodeStatus::unsupported:return R::unsupported;
        case VoiceDecodeStatus::capacity:return R::capacity;
        case VoiceDecodeStatus::stale_epoch:return R::stale_epoch;
        case VoiceDecodeStatus::codec_error:
            // A poisoned decoder or failed replacement is a discontinuity.
            // Drop old audio and both resources for this sender.
            if(slot)discard(*slot);
            return R::codec_error;
        }
        if(!decoded.pcm_size||decoded.pcm_size>scratch.size()||decoded.pcm_size%4){
            if(slot)discard(*slot);
            else (void)decoders_.remove(epoch,voice.sender_id);
            return R::codec_error;
        }
        // Do not retry decoded packets: codec state already advanced.
        // Strict mode retains whole-frame rejection. The opt-in managed
        // policy may enqueue a prefix and must expose the dropped suffix.
        std::size_t accepted=0;
        const auto pcm=scratch.first(decoded.pcm_size);
        if constexpr(ManagedPolicy){
            accepted=mixer_.write(voice.sender_id,pcm).accepted_bytes;
        }else{
            if(mixer_.push(voice.sender_id,pcm)==Mixer::Input::accepted)
                accepted=decoded.pcm_size;
        }
        if(!accepted){
            if(!slot)(void)decoders_.remove(epoch,voice.sender_id);
            return R::overflow;
        }
        if(!slot){slot=free;slot->sender=voice.sender_id;}
        slot->last_queued=now;
        return accepted==decoded.pcm_size?R::queued:R::partial;
    }
    [[nodiscard]] std::optional<std::size_t> pull(std::uint64_t epoch,
        std::span<std::uint8_t> pcm) noexcept
    {
        if(!active_||epoch!=epoch_)return std::nullopt;
        if constexpr(ManagedPolicy)return mixer_.read(pcm,0,pcm.size());
        else return mixer_.pull(pcm);
    }
    [[nodiscard]] bool remove(std::uint64_t epoch,std::uint16_t sender) noexcept
    {
        if(!active_||epoch!=epoch_||!sender)return false;
        for(auto& slot:slots_)if(slot.sender==sender){discard(slot);return true;}
        return false;
    }
    // A single idle policy expires both decoder and queued PCM. Only
    // successfully queued frames refresh activity; overflow does not.
    [[nodiscard]] std::optional<std::size_t> expire(std::uint64_t epoch,
        std::uint64_t now,std::uint64_t idle_ms) noexcept
    {
        if(!active_||epoch!=epoch_||now<last_now_||!idle_ms)return std::nullopt;
        last_now_=now;std::size_t removed=0;
        for(auto& slot:slots_)if(slot.sender&&now-slot.last_queued>=idle_ms){
            discard(slot);++removed;
        }
        return removed;
    }
private:
    struct Slot {std::uint16_t sender=0;std::uint64_t last_queued=0;};
    void discard(Slot& slot) noexcept
    {
        (void)decoders_.remove(epoch_,slot.sender);
        (void)mixer_.remove(slot.sender);slot={};
    }
    VoiceDecoderPool<Senders> decoders_;
    Mixer mixer_;
    std::array<Slot,Senders> slots_{};
    std::uint64_t epoch_=0,last_now_=0;
    bool active_=false;
};
} // namespace mssv::ts
#endif
