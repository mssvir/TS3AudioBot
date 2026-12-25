// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_voice_mix_abi.h"
#include "mssv/native_voice_receive_owner.h"
#include "mssv/opus_stream.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
using Handle=std::unique_ptr<mssv_voice_mix,decltype(&mssv_voice_mix_destroy)>;
using Encoder=std::unique_ptr<mssv_opus_stream,decltype(&mssv_opus_destroy)>;
using Decoder=std::unique_ptr<mssv_opus_decoder,decltype(&mssv_opus_decoder_destroy)>;
Handle make()
{
    mssv_voice_mix* raw=nullptr;
    require(mssv_voice_mix_create(&raw)==0&&raw,"create");
    return Handle(raw,mssv_voice_mix_destroy);
}
std::vector<uint8_t> packet(uint32_t channels)
{
    mssv_opus_stream* raw=nullptr;
    require(mssv_opus_create(channels,32000,&raw)==0&&raw,"encoder");
    Encoder enc(raw,mssv_opus_destroy);
    std::array<uint8_t,3840> pcm{};
    for(std::size_t i=0;i<pcm.size();++i)pcm[i]=static_cast<uint8_t>(i*17+i/7);
    std::array<uint8_t,1275> out{};
    uint32_t consumed=0,n=0;
    require(mssv_opus_push(enc.get(),pcm.data(),1920*channels,&consumed,out.data(),out.size(),&n)==1&&consumed==1920*channels,"encode");
    return {out.begin(),out.begin()+n};
}
std::vector<uint8_t> payload(uint16_t sender,uint8_t codec,const std::vector<uint8_t>& audio)
{
    std::vector<uint8_t> out{0,1,static_cast<uint8_t>(sender>>8),static_cast<uint8_t>(sender),codec};
    out.insert(out.end(),audio.begin(),audio.end());return out;
}
int32_t push(mssv_voice_mix* s,uint64_t epoch,uint32_t whisper,const std::vector<uint8_t>& p,uint64_t now)
{return mssv_voice_mix_push(s,epoch,whisper,p.data(),static_cast<uint32_t>(p.size()),now);}
uint32_t count(mssv_voice_mix* s,uint64_t epoch)
{uint32_t n=99;require(mssv_voice_mix_count(s,epoch,&n)==0,"count");return n;}
std::array<uint8_t,3840> decode(uint32_t channels,const std::vector<uint8_t>& p)
{
    mssv_opus_decoder* raw=nullptr;
    require(mssv_opus_decoder_create(channels,&raw)==0&&raw,"decoder");
    Decoder dec(raw,mssv_opus_decoder_destroy);
    std::array<uint8_t,8192> scratch{};uint32_t n=0;
    require(mssv_opus_decode(dec.get(),p.data(),p.size(),scratch.data(),scratch.size(),&n)==1&&n==3840,"decode");
    std::array<uint8_t,3840> result{};std::copy_n(scratch.begin(),n,result.begin());return result;
}
int32_t sample(const uint8_t* p){const auto n=int32_t(p[0])|(int32_t(p[1])<<8);return n>=32768?n-65536:n;}
void mixed()
{
    auto s=make();require(mssv_voice_mix_begin(s.get(),1)==0,"begin");
    const auto a=packet(1),b=packet(2);
    require(push(s.get(),1,0,payload(1,4,a),1)==1&&push(s.get(),1,1,payload(2,5,b),2)==1&&count(s.get(),1)==2,"two senders");
    auto ar=decode(1,a),br=decode(2,b);
    std::array<uint8_t,8192> out;out.fill(0x5a);uint32_t n=0;
    require(mssv_voice_mix_pull(s.get(),1,out.data(),out.size(),&n)==0&&n==3840,"pull mixed");
    for(std::size_t i=0;i<n;i+=2)
        require(sample(out.data()+i)==std::clamp(sample(ar.data()+i)+sample(br.data()+i),-32768,32767),"PCM parity");
    require(std::all_of(out.begin()+n,out.end(),[](auto x){return x==0x5a;}),"output tail");
    require(mssv_voice_mix_pull(s.get(),1,out.data(),out.size(),&n)==0&&n==0,"drained");
}
void bounds()
{
    auto s=make();const auto p=payload(1,5,packet(2));std::array<uint8_t,8> out;out.fill(0x5a);
    uint32_t n=99;
    require(mssv_voice_mix_abi_version()==1&&mssv_voice_mix_create(nullptr)==MSSV_VOICE_MIX_INVALID,"ABI");
    require(mssv_voice_mix_begin(s.get(),1)==0&&mssv_voice_mix_begin(s.get(),2)==MSSV_VOICE_MIX_STALE,"active begin");
    require(push(s.get(),0,0,p,0)==MSSV_VOICE_MIX_STALE,"stale push");
    require(push(s.get(),1,2,p,0)==MSSV_VOICE_MIX_INVALID&&push(s.get(),1,0,{0,0,0,0,5},0)==MSSV_VOICE_MIX_INVALID,"invalid input");
    require(push(s.get(),1,0,payload(1,0,{1}),0)==MSSV_VOICE_MIX_UNSUPPORTED&&count(s.get(),1)==0,"unsupported");
    require(mssv_voice_mix_pull(s.get(),1,out.data(),7,&n)==MSSV_VOICE_MIX_INVALID&&n==0&&out[0]==0x5a,"alignment");
    require(mssv_voice_mix_pull(s.get(),2,out.data(),8,&n)==MSSV_VOICE_MIX_STALE&&n==0&&out[0]==0x5a,"stale output");
    require(mssv_voice_mix_pull(s.get(),1,nullptr,0,&n)==0&&n==0,"empty pull");
}
void retirement()
{
    auto s=make();auto audio=packet(2);require(mssv_voice_mix_begin(s.get(),7)==0,"begin");
    for(uint16_t i=1;i<=8;++i)require(push(s.get(),7,0,payload(i,5,audio),i)==1,"capacity fill");
    require(push(s.get(),7,0,payload(9,5,audio),9)==MSSV_VOICE_MIX_CAPACITY&&count(s.get(),7)==8,"capacity");
    require(mssv_voice_mix_remove(s.get(),6,1)==MSSV_VOICE_MIX_STALE&&count(s.get(),7)==8,"stale remove");
    require(mssv_voice_mix_remove(s.get(),7,1)==0&&mssv_voice_mix_remove(s.get(),7,1)==MSSV_VOICE_MIX_ABSENT,"remove");
    require(push(s.get(),7,1,payload(9,5,audio),10)==1,"reuse");
    uint32_t n=0;
    require(mssv_voice_mix_expire(s.get(),7,10,5,&n)==0&&n==4&&count(s.get(),7)==4,"expire only old");
    require(mssv_voice_mix_close(s.get(),6)==MSSV_VOICE_MIX_STALE&&mssv_voice_mix_close(s.get(),7)==0,"close");
    require(mssv_voice_mix_begin(s.get(),7)==MSSV_VOICE_MIX_STALE&&mssv_voice_mix_begin(s.get(),8)==0,"new epoch");
    std::array<uint8_t,3840> pcm{};
    require(count(s.get(),8)==0&&mssv_voice_mix_pull(s.get(),8,pcm.data(),pcm.size(),&n)==0&&n==0,"empty new epoch");
}
void pressure()
{
    auto s=make();auto p=payload(1,5,packet(2));require(mssv_voice_mix_begin(s.get(),1)==0,"begin");
    for(unsigned i=0;i<10;++i)require(push(s.get(),1,0,p,i)==(i<8?MSSV_VOICE_MIX_QUEUED:i==8?MSSV_VOICE_MIX_PARTIAL:MSSV_VOICE_MIX_OVERFLOW),"prefix and overflow");
    require(push(s.get(),1,1,payload(2,5,packet(2)),10)==1,"second sender");
    std::array<uint8_t,32768> out{};uint32_t n=0;
    require(mssv_voice_mix_pull(s.get(),1,out.data(),out.size(),&n)==0&&n==4096,"multi cap");
    require(mssv_voice_mix_remove(s.get(),1,2)==0,"remove second");
    require(mssv_voice_mix_pull(s.get(),1,out.data(),out.size(),&n)==0&&n==28672,"single remainder");
}
void owner_boundary(){
    using namespace mssv::ts;
    using A=VoiceReceiveAdmission::Result;
    using P=VoicePacketProtection;
    VoicePeer peer{};peer.address[0]=127;peer.address[3]=1;peer.port=12401;
    auto wrong=peer;++wrong.port;
    auto p=payload(7,5,packet(2));
    auto owner=std::make_shared<NativeVoiceReceiveOwner>(50,4);
    ConnectionVoiceBinding first(1,peer);
    require(first.attach(owner,0),"first binding");
    require(first.receive(peer,P::authenticated,false,{1,0},p,0).admission==A::unknown_sender&&owner->count(1).size==0,"unknown never allocates");
    require(owner->add_sender(1,7,0),"admit sender");
    require(first.receive(peer,P::cleartext,false,{2,0},p,0).admission==A::unauthenticated,"cleartext rejected");
    require(first.receive(wrong,P::authenticated,false,{2,0},p,0).admission==A::endpoint,"wrong endpoint");
    auto accepted=first.receive(peer,P::authenticated,false,{2,0},p,0);
    require(accepted.admission==A::accepted&&accepted.native_status==MSSV_VOICE_MIX_QUEUED&&owner->count(1).size==1,"authorized decode");
    require(first.sender_left(7)&&owner->count(1).size==0,"departure");
    std::array<std::uint8_t,3840> out{};
    require(owner->pull(1,out).size==0,"retired PCM");
    first.close();require(!first.attach(owner,0),"single use");
    ConnectionVoiceBinding second(2,peer);require(second.attach(owner,0)&&owner->add_sender(2,7,0),"replacement");
    require(first.receive(peer,P::authenticated,false,{3,0},p,0).admission==A::stale&&!first.sender_left(7),"stale binding");
    require(owner->pull(1,out).status==MSSV_VOICE_MIX_STALE&&owner->pull(2,out).size==0,"epoch isolation");
    require(second.receive(peer,P::authenticated,false,{1,0},p,0).native_status==MSSV_VOICE_MIX_QUEUED,"replacement PCM");
    second.close();require(owner->count(2).status==MSSV_VOICE_MIX_STALE,"close");
    NativeVoiceReceiveOwner pressure(100,12);require(pressure.begin(1,peer,0)&&pressure.add_sender(1,7,0),"pressure begin");
    for(std::uint16_t id=1;id<=10;++id){
        auto r=pressure.push(1,peer,P::authenticated,false,{id,0},p,0);
        require(r.admission==A::accepted&&r.native_status==(id<=8?MSSV_VOICE_MIX_QUEUED:id==9?MSSV_VOICE_MIX_PARTIAL:MSSV_VOICE_MIX_OVERFLOW),"pressure results");
    }
    std::array<std::uint8_t,32768> full{};
    require(pressure.pull(1,full).size==full.size(),"full drain");
    require(pressure.push(1,peer,P::authenticated,false,{10,0},p,1).admission==A::replay,"overflow replay");
    require(pressure.expire(1,10,10).size==1&&pressure.count(1).size==0,"idle codec expiry");
    require(pressure.push(1,peer,P::authenticated,false,{11,0},p,10).native_status==MSSV_VOICE_MIX_QUEUED,"new codec");
    require(pressure.close(1),"pressure close");
}

}
int main()
{
    try{
        owner_boundary();
        bounds();std::cout<<"VOICE_MIX_ABI_PASS bounds\n";
        mixed();std::cout<<"VOICE_MIX_ABI_PASS stereo-parity\n";
        retirement();std::cout<<"VOICE_MIX_ABI_PASS retirement\n";
        pressure();std::cout<<"VOICE_MIX_ABI_PASS backpressure\n";
        std::cout<<"VOICE_MIX_ABI_ALL_PASS cases=4\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
