// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TEST_VOICE_RECEIVER_H
#define MSSV_TEST_VOICE_RECEIVER_H

#include "mssv/ts_client_event.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_voice_decoder_pool.h"
#include <openssl/crypto.h>
#include <cstdio>

namespace mssv::ts {
// Test-only, one sender, one contiguous 20 ms reference track. The owner
// passes authenticated ordered commands after checking its own membership.
// PCM goes to a private pipe; only counts and status belong in runner logs.
class TestVoiceReceiver final {
public:
    static constexpr unsigned max_packets=1500;
    TestVoiceReceiver(const ClientUid& sender,std::uint64_t channel,unsigned packets,
        std::FILE* output=stderr) noexcept
        :uid_(sender),channel_(channel),expected_(packets),output_(output){}
    ~TestVoiceReceiver(){OPENSSL_cleanse(uid_.data(),uid_.size());}
    bool begin(std::uint64_t epoch) noexcept
    {
        epoch_=epoch;
        return output_&&expected_>0&&expected_<=max_packets&&decoders_.begin(epoch);
    }
    bool observe(std::string_view wire) noexcept
    {
        const auto kind=notification_kind(wire.substr(0,wire.find(' ')));
        if(kind!=NotificationKind::ClientEnterView&&kind!=NotificationKind::ClientMoved&&
            kind!=NotificationKind::ClientLeftView)return true;
        std::array<ClientEventView,command_row_limit> events{};
        const auto count=parse_client_events(wire,events);
        if(!count)return false;
        for(const auto& event:std::span{events}.first(*count)){
            // A matching sender must enter after the receiver is ready.
            // Reject any later move, leave or reuse of that client ID.
            if(sender_&&event.client_id==sender_)return false;
            if(event.kind!=ClientEventKind::enter||!event.uid)continue;
            ClientUid candidate{};
            const auto length=unescape_command_value(*event.uid,candidate);
            if(!length||*length!=candidate.size()||candidate!=uid_)continue;
            if(sender_||event.target_channel!=channel_)return false;
            sender_=event.client_id;
            std::puts("receiver_sender_uid_channel_verified");
            std::fflush(stdout);
        }
        return true;
    }
    IncomingVoiceSink sink() noexcept {return {this,&consume,true};}
    bool complete() const noexcept {return !failed_&&packets_==expected_;}
    bool failed() const noexcept {return failed_;}
    bool close() noexcept {return decoders_.close(epoch_);}
    void report() const noexcept
    {
        std::printf("receiver_packets=%u authenticated=%u cleartext=%u pcm_bytes=%u\n",
            packets_,authenticated_,packets_-authenticated_,packets_*3840u);
    }
private:
    static bool consume(void* p,const IncomingVoiceView& voice,VoicePacketProtection protection) noexcept
    {
        auto& self=*static_cast<TestVoiceReceiver*>(p);
        if(!self.sender_||voice.sender_id!=self.sender_||voice.whisper)return false;
        if(self.complete()||self.failed_)return false;
        if(voice.codec!=VoiceCodec::opus_music||
            (self.packets_&&voice.voice_id!=static_cast<std::uint16_t>(self.last_id_+1))){
            self.failed_=true;return false;
        }
        std::array<std::uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> pcm{};
        const auto decoded=self.decoders_.decode(self.epoch_,voice,self.packets_,pcm);
        if(decoded.status!=VoiceDecodeStatus::decoded||decoded.pcm_size!=3840||
            std::fwrite(pcm.data(),1,decoded.pcm_size,self.output_)!=decoded.pcm_size){
            self.failed_=true;return false;
        }
        self.last_id_=voice.voice_id;++self.packets_;
        if(protection==VoicePacketProtection::authenticated)++self.authenticated_;
        return true;
    }
    ClientUid uid_{};
    std::uint64_t channel_,epoch_=0;
    unsigned expected_,packets_=0,authenticated_=0;
    std::FILE* output_;
    std::uint16_t sender_=0,last_id_=0;
    bool failed_=false;
    VoiceDecoderPool<1> decoders_;
};
} // namespace mssv::ts
#endif
