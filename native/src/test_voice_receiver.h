// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TEST_VOICE_RECEIVER_H
#define MSSV_TEST_VOICE_RECEIVER_H

#include "mssv/ts_channel_event.h"
#include "mssv/ts_command_response.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_voice_decoder_pool.h"
#include <openssl/crypto.h>
#include <cstdio>

namespace mssv::ts {
// A scoped subscription is a separate tracked operation, not a substitute
// for the authenticated self-channel snapshot or sender UID/channel proof.
inline constexpr std::uint64_t receiver_subscription_token=2;
[[nodiscard]] inline bool verify_receiver_subscription(const ResponseResult& response) noexcept
{
    return response.kind==ResponseInput::completed&&response.request&&
        response.request->token==receiver_subscription_token&&response.error&&
        response.error->ok()&&response.body.empty();
}
// Test-only, one sender, one contiguous 20 ms reference track. The owner
// passes authenticated ordered commands after checking its own membership.
// PCM goes to a private pipe; only counts and status belong in runner logs.
class TestVoiceReceiver final {
public:
    static constexpr unsigned max_packets=1500;
    struct AdmissionStats {
        std::size_t enters=0,channel_matches=0,uid_present=0,uid_matches=0;
        std::size_t voice_candidates=0,voice_without_sender=0,voice_other_sender=0;
    };
    [[nodiscard]] AdmissionStats admission_stats() const noexcept {return stats_;}
    TestVoiceReceiver(const ClientUid& sender,std::uint64_t channel,unsigned packets,
        std::FILE* output=stderr) noexcept
        :uid_(sender),channel_(channel),expected_(packets),output_(output){}
    ~TestVoiceReceiver(){OPENSSL_cleanse(uid_.data(),uid_.size());}
    bool begin(std::uint64_t epoch) noexcept
    {
        // A probe is one-shot: no reused admission, decoder or statistics.
        if(epoch_||!epoch||!channel_||!output_||!expected_||expected_>max_packets||
            !decoders_.begin(epoch))return false;
        epoch_=epoch;active_=true;return true;
    }
    bool observe(std::string_view wire,bool admit_sender=true) noexcept
    {
        if(!active_||failed_)return false;
        command_detail::skip_spaces(wire);
        const auto kind=notification_kind(wire.substr(0,wire.find(' ')));
        if(kind==NotificationKind::ChannelUnsubscribed){
            std::array<ChannelEventView,command_row_limit> events{};
            const auto count=parse_channel_events(wire,events);
            if(!count)return revoke();
            for(const auto& event:std::span{events}.first(*count))
                if(event.channel_id==channel_)return revoke();
            return true;
        }
        // While the subscription is pending, only revocation matters.
        // Sender admission still requires a subsequent authenticated enter.
        if(!admit_sender)return true;
        if(kind!=NotificationKind::ClientEnterView&&kind!=NotificationKind::ClientMoved&&
            kind!=NotificationKind::ClientLeftView)return true;
        std::array<ClientEventView,command_row_limit> events{};
        const auto count=parse_client_events(wire,events);
        if(!count)return revoke();
        for(const auto& event:std::span{events}.first(*count)){
            // A matching sender must enter after the receiver is ready.
            // Reject any later move, leave or reuse of that client ID.
            if(sender_&&event.client_id==sender_)return revoke();
            if(event.kind!=ClientEventKind::enter)continue;
            ++stats_.enters;
            if(event.target_channel==channel_)++stats_.channel_matches;
            if(!event.uid)continue;
            ++stats_.uid_present;
            ClientUid candidate{};
            const auto length=unescape_command_value(*event.uid,candidate);
            const bool match=length&&*length==candidate.size()&&candidate==uid_;
            OPENSSL_cleanse(candidate.data(),candidate.size());
            if(!match)continue;
            ++stats_.uid_matches;
            if(sender_||event.target_channel!=channel_)return revoke();
            sender_=event.client_id;
            std::puts("receiver_sender_uid_channel_verified");
            std::fflush(stdout);
        }
        return true;
    }
    IncomingVoiceSink sink() noexcept {return {this,&consume,true};}
    bool complete() const noexcept {return !failed_&&packets_==expected_;}
    bool failed() const noexcept {return failed_;}
    bool close() noexcept
    {
        if(!active_)return false;
        active_=false;sender_=0;
        return decoders_.close(epoch_);
    }
    void report() const noexcept
    {
        std::printf("receiver_packets=%u authenticated=%u cleartext=%u pcm_bytes=%u\n",
            packets_,authenticated_,packets_-authenticated_,packets_*3840u);
        std::printf("receiver_admission enters=%zu channel_matches=%zu uid_present=%zu uid_matches=%zu voice_candidates=%zu no_sender=%zu other_sender=%zu\n",
            stats_.enters,stats_.channel_matches,stats_.uid_present,stats_.uid_matches,
            stats_.voice_candidates,stats_.voice_without_sender,stats_.voice_other_sender);
    }
private:
    bool revoke() noexcept {failed_=true;sender_=0;return false;}
    static bool consume(void* p,const IncomingVoiceView& voice,VoicePacketProtection protection) noexcept
    {
        auto& self=*static_cast<TestVoiceReceiver*>(p);
        if(!self.active_||self.failed_)return false;
        ++self.stats_.voice_candidates;
        if(!self.sender_){++self.stats_.voice_without_sender;return false;}
        if(voice.sender_id!=self.sender_){++self.stats_.voice_other_sender;return false;}
        if(voice.whisper)return false;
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
    bool active_=false,failed_=false;
    AdmissionStats stats_{};
    VoiceDecoderPool<1> decoders_;
};
} // namespace mssv::ts
#endif
