// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_voice_mix_abi.h"
#include "mssv/ts_voice_mix_session.h"
#include <new>

using namespace mssv::ts;
struct mssv_voice_mix {
    VoiceMixSession<MSSV_VOICE_MIX_SENDERS,8192,true> mix;
    std::array<std::uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> scratch{};
    std::uint64_t epoch=0;
    bool active=false;
    bool current(std::uint64_t value) const noexcept {return active&&value==epoch;}
};
uint32_t mssv_voice_mix_abi_version(void) {return MSSV_VOICE_MIX_ABI_VERSION;}
int32_t mssv_voice_mix_create(mssv_voice_mix** out)
{
    if(!out)return MSSV_VOICE_MIX_INVALID;
    *out=new(std::nothrow) mssv_voice_mix;
    return *out?MSSV_VOICE_MIX_OK:MSSV_VOICE_MIX_ALLOCATION_FAILED;
}
void mssv_voice_mix_destroy(mssv_voice_mix* session){delete session;}
int32_t mssv_voice_mix_begin(mssv_voice_mix* session,uint64_t epoch)
{
    if(!session||!epoch)return MSSV_VOICE_MIX_INVALID;
    if(!session->mix.begin(epoch))return MSSV_VOICE_MIX_STALE;
    session->epoch=epoch;session->active=true;return MSSV_VOICE_MIX_OK;
}
int32_t mssv_voice_mix_close(mssv_voice_mix* session,uint64_t epoch)
{
    if(!session)return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch)||!session->mix.close(epoch))return MSSV_VOICE_MIX_STALE;
    session->active=false;return MSSV_VOICE_MIX_OK;
}
int32_t mssv_voice_mix_push(mssv_voice_mix* session,uint64_t epoch,
    uint32_t whisper,const uint8_t* payload,uint32_t bytes,uint64_t now_ms)
{
    if(!session||!payload||whisper>1||bytes<6||bytes>inbound_voice_payload_limit)
        return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch))return MSSV_VOICE_MIX_STALE;
    const auto voice=parse_incoming_voice(whisper?Type::voice_whisper:Type::voice,{payload,bytes});
    if(!voice)return MSSV_VOICE_MIX_INVALID;
    switch(session->mix.push(epoch,*voice,now_ms,session->scratch)){
        case VoiceMixInput::queued:return MSSV_VOICE_MIX_QUEUED;
        case VoiceMixInput::partial:return MSSV_VOICE_MIX_PARTIAL;
        case VoiceMixInput::overflow:return MSSV_VOICE_MIX_OVERFLOW;
        case VoiceMixInput::stale_epoch:return MSSV_VOICE_MIX_STALE;
        case VoiceMixInput::invalid:return MSSV_VOICE_MIX_INVALID;
        case VoiceMixInput::unsupported:return MSSV_VOICE_MIX_UNSUPPORTED;
        case VoiceMixInput::capacity:return MSSV_VOICE_MIX_CAPACITY;
        case VoiceMixInput::codec_error:return MSSV_VOICE_MIX_CODEC_ERROR;
    }
    return MSSV_VOICE_MIX_CODEC_ERROR;
}
int32_t mssv_voice_mix_pull(mssv_voice_mix* session,uint64_t epoch,
    uint8_t* pcm,uint32_t capacity,uint32_t* written)
{
    if(written)*written=0;
    if(!session||!written||(!pcm&&capacity)||capacity>MSSV_VOICE_MIX_READ_CAPACITY||capacity%4)
        return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch))return MSSV_VOICE_MIX_STALE;
    if(!capacity)return MSSV_VOICE_MIX_OK;
    const auto result=session->mix.pull(epoch,{pcm,capacity});
    if(!result)return MSSV_VOICE_MIX_INVALID;
    *written=static_cast<uint32_t>(*result);return MSSV_VOICE_MIX_OK;
}
int32_t mssv_voice_mix_remove(mssv_voice_mix* session,uint64_t epoch,uint32_t sender)
{
    if(!session||!sender||sender>65535)return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch))return MSSV_VOICE_MIX_STALE;
    return session->mix.remove(epoch,static_cast<uint16_t>(sender))?MSSV_VOICE_MIX_OK:MSSV_VOICE_MIX_ABSENT;
}
int32_t mssv_voice_mix_expire(mssv_voice_mix* session,uint64_t epoch,uint64_t now_ms,
    uint64_t idle_ms,uint32_t* removed)
{
    if(removed)*removed=0;
    if(!session||!removed||!idle_ms)return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch))return MSSV_VOICE_MIX_STALE;
    const auto result=session->mix.expire(epoch,now_ms,idle_ms);
    if(!result)return MSSV_VOICE_MIX_INVALID;
    *removed=static_cast<uint32_t>(*result);return MSSV_VOICE_MIX_OK;
}
int32_t mssv_voice_mix_count(mssv_voice_mix* session,uint64_t epoch,uint32_t* count)
{
    if(count)*count=0;
    if(!session||!count)return MSSV_VOICE_MIX_INVALID;
    if(!session->current(epoch))return MSSV_VOICE_MIX_STALE;
    *count=static_cast<uint32_t>(session->mix.size());return MSSV_VOICE_MIX_OK;
}
