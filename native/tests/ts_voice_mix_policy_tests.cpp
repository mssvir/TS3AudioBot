// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_voice_mix_session.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace mssv::ts;
using R=VoiceMixInput;
void expect(bool v,const char* msg){if(!v)throw std::runtime_error(msg);}
using Encoder=std::unique_ptr<mssv_opus_stream,decltype(&mssv_opus_destroy)>;
using Decoder=std::unique_ptr<mssv_opus_decoder,decltype(&mssv_opus_decoder_destroy)>;
void receive_policy()
{
    mssv_opus_stream* enc=nullptr;
    expect(mssv_opus_create(2,32000,&enc)==MSSV_OPUS_NEED_MORE&&enc,"encoder");
    Encoder encoder(enc,mssv_opus_destroy);
    mssv_opus_decoder* dec=nullptr;
    expect(mssv_opus_decoder_create(2,&dec)==MSSV_OPUS_NEED_MORE&&dec,"reference decoder");
    Decoder reference(dec,mssv_opus_decoder_destroy);
    VoiceMixSession<2,8192,true> managed;
    VoiceMixSession<2> strict;
    expect(managed.begin(1)&&strict.begin(1),"session begin");
    std::array<std::uint8_t,3840> input{};
    std::array<std::uint8_t,1275> packet{};
    std::array<std::uint8_t,MSSV_OPUS_DECODE_PCM_CAPACITY> scratch{},ref{};
    std::vector<std::uint8_t> expected;
    for(unsigned i=0;i<10;++i){
        for(std::size_t j=0;j<input.size();++j)
            input[j]=static_cast<std::uint8_t>(i*31+j*17+j/7);
        std::uint32_t used=0,bytes=0,decoded=0;
        expect(mssv_opus_push(enc,input.data(),input.size(),&used,packet.data(),packet.size(),&bytes)==MSSV_OPUS_PACKET&&used==input.size(),"real packet");
        expect(mssv_opus_decode(dec,packet.data(),bytes,ref.data(),ref.size(),&decoded)==MSSV_OPUS_PACKET&&decoded==3840,"reference PCM");
        IncomingVoiceView voice{static_cast<std::uint16_t>(i),1,VoiceCodec::opus_music,false,std::span{packet}.first(bytes)};
        const auto a=managed.push(1,voice,i,scratch),b=strict.push(1,voice,i,scratch);
        expect(a==(i<8?R::queued:i==8?R::partial:R::overflow),"managed prefix result");
        expect(b==(i<8?R::queued:R::overflow),"strict default result");
        const auto take=std::min<std::size_t>(decoded,32768-expected.size());
        expected.insert(expected.end(),ref.begin(),ref.begin()+take);
    }
    std::array<std::uint8_t,32768> out{};
    expect(managed.pull(1,out)==32768&&std::equal(out.begin(),out.end(),expected.begin()),"managed exact queued PCM");
    expect(strict.pull(1,out)==30720&&std::equal(out.begin(),out.begin()+30720,expected.begin()),"strict exact whole frames");
    expect(managed.pull(1,out)==0&&managed.expire(1,20,12)==1&&managed.size()==0,"partial refresh and cleanup");
    expect(!managed.pull(2,out)&&!managed.close(2)&&managed.close(1)&&strict.close(1),"epoch isolation");
    expect(managed.begin(2)&&managed.pull(2,out)==0&&managed.close(2),"new session empty");
}
}
int main()
{
    try{receive_policy();std::cout<<"native voice mix policy tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
