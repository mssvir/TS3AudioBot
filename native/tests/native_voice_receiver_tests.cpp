// Licensed under the Open Software License v. 3.0.
#include "../src/test_voice_receiver.h"
#include <cstdlib>

using namespace mssv::ts;

namespace {
struct FileCloser {
    void operator()(std::FILE* file) const noexcept {(void)std::fclose(file);}
};

void expect(bool condition)
{
    if(!condition)std::abort();
}
}

int main()
{
    // A scoped, correlated subscription does not accept a wrong token,
    // a denied response, body, or an unfinished request as readiness.
    std::array<char,128> body{},wire{};
    CommandResponse subscription(body);
    const std::array<CommandField,1> fields{{{"cid","401"}}};
    auto prepared=subscription.prepare("channelsubscribe",fields,receiver_subscription_token,0,5000,wire);
    expect(prepared&&std::string_view(wire.data(),prepared->wire_size)==
        "channelsubscribe cid=401 return_code=1");
    expect(subscription.mark_admitted());
    expect(!verify_receiver_subscription(subscription.receive("notifychannelsubscribed cid=401",1)));
    const auto success=subscription.receive("error id=0 msg=ok return_code=1",2);
    expect(verify_receiver_subscription(success));
    auto wrong=success;wrong.request->token=99;
    expect(!verify_receiver_subscription(wrong));
    wrong=success;wrong.error->id=1;
    expect(!verify_receiver_subscription(wrong));
    wrong=success;wrong.body="cid=401";
    expect(!verify_receiver_subscription(wrong));
    wrong=success;wrong.kind=ResponseInput::body;
    expect(!verify_receiver_subscription(wrong));
    ClientUid uid{};
    constexpr std::string_view expected_uid="abcdefghijklmnopqrstuvwxyza=";
    std::copy(expected_uid.begin(),expected_uid.end(),uid.begin());
    std::unique_ptr<std::FILE,FileCloser> output(std::tmpfile());
    expect(static_cast<bool>(output));
    TestVoiceReceiver receiver(uid,401,2,output.get());
    expect(receiver.begin(1));

    mssv_opus_stream* raw=nullptr;
    expect(mssv_opus_create(2,96000,&raw)==MSSV_OPUS_NEED_MORE);
    std::unique_ptr<mssv_opus_stream,decltype(&mssv_opus_destroy)> encoder(raw,mssv_opus_destroy);
    std::array<std::uint8_t,3840> pcm{};
    std::array<std::uint8_t,MSSV_OPUS_PACKET_CAPACITY> packet{};
    std::uint32_t consumed=0,size=0;
    expect(mssv_opus_push(encoder.get(),pcm.data(),pcm.size(),&consumed,packet.data(),
        packet.size(),&size)==MSSV_OPUS_PACKET&&consumed==pcm.size());
    auto sink=receiver.sink();
    IncomingVoiceView voice{65535,42,VoiceCodec::opus_music,false,std::span{packet}.first(size)};
    expect(!sink.consume(sink.context,voice,VoicePacketProtection::authenticated));
    expect(receiver.observe("notifycliententerview cfid=0 ctid=401 clid=40"));
    expect(receiver.observe("notifycliententerview cfid=0 ctid=401 clid=41 client_unique_identifier=other"));
    expect(receiver.observe("notifycliententerview cfid=0 ctid=401 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza="));
    voice.sender_id=41;
    expect(!sink.consume(sink.context,voice,VoicePacketProtection::cleartext));
    voice.sender_id=42;
    expect(sink.consume(sink.context,voice,VoicePacketProtection::cleartext));
    expect(!receiver.complete());
    expect(mssv_opus_push(encoder.get(),pcm.data(),pcm.size(),&consumed,packet.data(),
        packet.size(),&size)==MSSV_OPUS_PACKET);
    voice.voice_id=0;voice.audio=std::span{packet}.first(size);
    expect(sink.consume(sink.context,voice,VoicePacketProtection::authenticated));
    expect(receiver.complete()&&std::ftell(output.get())==7680);
    const auto stats=receiver.admission_stats();
    expect(stats.enters==3&&stats.channel_matches==3&&stats.uid_present==2&&
        stats.uid_matches==1&&stats.voice_candidates==4&&stats.voice_without_sender==1&&
        stats.voice_other_sender==1);
    expect(!receiver.observe("notifyclientmoved clid=42 ctid=402"));
    expect(receiver.failed()&&!receiver.complete());
    expect(!receiver.observe("notifycliententerview cfid=0 ctid=401 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza="));
    expect(!sink.consume(sink.context,voice,VoicePacketProtection::authenticated));
    expect(receiver.close());
    expect(!receiver.begin(2)&&!receiver.close());

    TestVoiceReceiver pending(uid,401,2,output.get());
    expect(pending.begin(4));
    expect(pending.observe("notifycliententerview cfid=0 ctid=401 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza=",false));
    expect(pending.admission_stats().uid_matches==0);
    expect(pending.observe("notifychannelunsubscribed cid=402",false));
    expect(!pending.observe("notifychannelunsubscribed cid=402|cid=401",false));
    expect(pending.failed());
    expect(!pending.observe("notifychannelsubscribed cid=401"));
    expect(pending.close());

    TestVoiceReceiver unsubscribed(uid,401,2,output.get());
    expect(unsubscribed.begin(5));
    expect(unsubscribed.observe("notifycliententerview cfid=0 ctid=401 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza="));
    auto revoked_sink=unsubscribed.sink();
    expect(!unsubscribed.observe("  notifychannelunsubscribed cid=401"));
    expect(!revoked_sink.consume(revoked_sink.context,voice,VoicePacketProtection::authenticated));
    expect(unsubscribed.close());

    TestVoiceReceiver malformed(uid,401,2,output.get());
    expect(malformed.begin(6));
    expect(!malformed.observe("notifychannelunsubscribed cid=bad")&&malformed.failed());
    expect(malformed.close());

    TestVoiceReceiver wrong_channel(uid,401,2,output.get());
    expect(wrong_channel.begin(2));
    expect(!wrong_channel.observe("notifycliententerview cfid=0 ctid=402 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza="));
    expect(wrong_channel.close());

    TestVoiceReceiver gap(uid,401,2,output.get());
    expect(gap.begin(3));
    expect(gap.observe("notifycliententerview cfid=0 ctid=401 clid=42 client_unique_identifier=abcdefghijklmnopqrstuvwxyza="));
    sink=gap.sink();
    expect(sink.consume(sink.context,voice,VoicePacketProtection::authenticated));
    voice.voice_id=2;
    expect(!sink.consume(sink.context,voice,VoicePacketProtection::authenticated)&&gap.failed());
    expect(gap.close());
    std::puts("Native receiver sender admission, Opus PCM and sequence regression: PASS");
}
