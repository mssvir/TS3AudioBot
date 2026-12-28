// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_VOICE_DECODER_POOL_H
#define MSSV_TS_VOICE_DECODER_POOL_H
#include "mssv/opus_stream.h"
#include "mssv/ts_voice_payload.h"
#include <memory>

namespace mssv::ts {
enum class VoiceDecodeStatus { decoded, invalid, stale_epoch, unsupported, capacity, codec_error };
struct VoiceDecodeResult {
    VoiceDecodeStatus status;
    std::size_t pcm_size=0;
};
// Optional libopus path. One decoder per sender, replaced on codec
// change, like managed DecoderPipe. Lazily allocated codec states are
// bounded; no implicit eviction of another active sender. Owner must
// admit/rate-limit cleartext audio, serialize calls, order packets and
// remove departed clients. No authentication or jitter buffer here.
template<std::size_t Capacity=16>
class VoiceDecoderPool final {
    static_assert(Capacity>0&&Capacity<=65535);
public:
    VoiceDecoderPool()=default;
    VoiceDecoderPool(const VoiceDecoderPool&)=delete;
    VoiceDecoderPool& operator=(const VoiceDecoderPool&)=delete;
    [[nodiscard]] bool begin(std::uint64_t epoch) noexcept
    {
        if(active_||epoch<=epoch_)return false;
        epoch_=epoch;active_=true;last_now_=0;return true;
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!active_||epoch!=epoch_)return false;
        for(auto& slot:slots_)slot=Slot{};
        count_=0;active_=false;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] bool remove(std::uint64_t epoch,std::uint16_t sender) noexcept
    {
        if(!active_||epoch!=epoch_||!sender)return false;
        for(auto& slot:slots_)if(slot.sender==sender){
            slot=Slot{};--count_;return true;
        }
        return false;
    }
    // Explicit owner-driven idle cleanup; no background timer. Failed
    // packets cannot refresh the lifetime of a decoder.
    [[nodiscard]] std::optional<std::size_t> expire(std::uint64_t epoch,
        std::uint64_t now_ms,std::uint64_t idle_ms) noexcept
    {
        if(!active_||epoch!=epoch_||now_ms<last_now_||!idle_ms)return std::nullopt;
        last_now_=now_ms;std::size_t removed=0;
        for(auto& slot:slots_)if(slot.sender&&now_ms-slot.last_success>=idle_ms){
            slot=Slot{};++removed;
        }
        count_-=removed;return removed;
    }
    // Require full managed PCM capacity before allocating any codec.
    // Output and packet must be disjoint; no output retained by pool.
    [[nodiscard]] VoiceDecodeResult decode(std::uint64_t epoch,
        const IncomingVoiceView& voice,std::uint64_t now_ms,
        std::span<std::uint8_t> pcm) noexcept
    {
        using R=VoiceDecodeStatus;
        if(!active_||epoch!=epoch_)return {R::stale_epoch};
        if(!voice.sender_id||voice.audio.empty()||
            voice.audio.size()>inbound_voice_payload_limit-5||
            pcm.size()<MSSV_OPUS_DECODE_PCM_CAPACITY||now_ms<last_now_)
            return {R::invalid};
        if(voice.codec!=VoiceCodec::opus_voice&&voice.codec!=VoiceCodec::opus_music)
            return {R::unsupported};
        last_now_=now_ms;
        Slot* existing=nullptr;Slot* free=nullptr;
        for(auto& slot:slots_){
            if(slot.sender==voice.sender_id){existing=&slot;break;}
            if(!slot.sender&&!free)free=&slot;
        }
        if(!existing&&!free)return {R::capacity};
        const bool replace=!existing||existing->codec!=voice.codec;
        Handle fresh;
        if(replace){
            mssv_opus_decoder* raw=nullptr;
            const auto result=mssv_opus_decoder_create(voice.codec==VoiceCodec::opus_voice?1u:2u,&raw);
            fresh.reset(raw);
            if(result!=MSSV_OPUS_NEED_MORE||!fresh)return {R::codec_error};
        }
        auto* decoder=replace?fresh.get():existing->decoder.get();
        std::uint32_t bytes=0;
        const auto result=mssv_opus_decode(decoder,voice.audio.data(),
            static_cast<std::uint32_t>(voice.audio.size()),pcm.data(),
            MSSV_OPUS_DECODE_PCM_CAPACITY,&bytes);
        if(result!=MSSV_OPUS_PACKET){
            if(!replace&&(result==MSSV_OPUS_CODEC_ERROR||result==MSSV_OPUS_INVALID_STATE)){
                *existing=Slot{};--count_;
            }
            return {result==MSSV_OPUS_BAD_ARGUMENT?R::invalid:R::codec_error};
        }
        if(replace){
            auto* slot=existing?existing:free;
            if(!existing)++count_;
            slot->sender=voice.sender_id;slot->codec=voice.codec;
            slot->decoder=std::move(fresh);existing=slot;
        }
        existing->last_success=now_ms;return {R::decoded,bytes};
    }
private:
    struct Deleter {void operator()(mssv_opus_decoder* p) const noexcept {mssv_opus_decoder_destroy(p);}};
    using Handle=std::unique_ptr<mssv_opus_decoder,Deleter>;
    struct Slot {
        std::uint16_t sender=0;
        VoiceCodec codec=VoiceCodec::opus_voice;
        std::uint64_t last_success=0;
        Handle decoder;
    };
    std::array<Slot,Capacity> slots_{};
    std::size_t count_=0;
    std::uint64_t epoch_=0,last_now_=0;
    bool active_=false;
};
} // namespace mssv::ts
#endif
