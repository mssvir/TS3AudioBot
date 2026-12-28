// Licensed under OSL-3.0. Opt-in native graph vs ABI boundary benchmark.
// Not a managed allocation comparison; both paths use the same linked codec.
#include "mssv/native_audio_codec_pipes.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <time.h>
using namespace mssv;
namespace {
constexpr unsigned warmup=32,measured=256;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Digest {
    std::uint64_t hash=14695981039346656037ULL;
    std::size_t count=0,bytes=0;
    void push(std::span<const std::uint8_t> data){
        ++count;bytes+=data.size();hash=(hash^data.size())*1099511628211ULL;
        for(auto c:data)hash=(hash^c)*1099511628211ULL;
    }
    bool operator==(const Digest&)const=default;
};
struct Sink final:audio::PassiveConsumer {
    Digest digest;
    bool active()const noexcept override{return true;}
    bool write(std::span<std::uint8_t> data,audio::Meta*)override{digest.push(data);return true;}
};
std::uint64_t cpu(){
    timespec t{};require(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)==0&&t.tv_sec>=0&&t.tv_nsec>=0&&t.tv_nsec<1000000000L,"thread clock");
    return static_cast<std::uint64_t>(t.tv_sec)*1000000000ULL+static_cast<std::uint64_t>(t.tv_nsec);
}
struct Sample {Digest digest;double elapsed_us,cpu_us;};
template<class Feed>Sample measure(Feed feed,Digest& digest,std::span<std::uint8_t> pcm,std::size_t frame,std::size_t chunk){
    auto run=[&](std::span<std::uint8_t> input){
        while(!input.empty()){auto size=std::min(chunk,input.size());feed(input.first(size));input=input.subspan(size);}
    };
    run(pcm.first(warmup*frame));digest={};
    auto start=std::chrono::steady_clock::now();auto c=cpu();
    run(pcm.subspan(warmup*frame));
    auto elapsed_cpu=cpu()-c;
    auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
    require(digest.count==measured&&digest.bytes>0&&elapsed_cpu>0&&elapsed+1.>=elapsed_cpu/1000.,"benchmark bounds");
    return {digest,elapsed,elapsed_cpu/1000.};
}
Sample graph(std::span<std::uint8_t> pcm,unsigned channels,std::size_t chunk){
    auto codec=channels==1?ts::catalog::Codec::OpusVoice:ts::catalog::Codec::OpusMusic;
    audio::EncoderPipe encoder(codec,channels==1?16384:32768);
    Sink sink;audio::Meta meta{};encoder.set_out(&sink);require(encoder.valid(),"graph encoder");
    return measure([&](auto data){require(encoder.write(data,&meta),"graph push");},sink.digest,pcm,1920*channels,chunk);
}
Sample abi(std::span<std::uint8_t> pcm,unsigned channels,std::size_t chunk){
    mssv_opus_stream* raw=nullptr;require(mssv_opus_create(channels,channels==1?16384:32768,&raw)==0&&raw,"ABI create");
    std::unique_ptr<mssv_opus_stream,decltype(&mssv_opus_destroy)> encoder(raw,&mssv_opus_destroy);
    Digest digest;std::array<std::uint8_t,1275> packet{};
    auto feed=[&](std::span<std::uint8_t> input){
        while(!input.empty()){
            std::uint32_t used=0,n=0;
            auto status=mssv_opus_push(encoder.get(),input.data(),static_cast<std::uint32_t>(input.size()),&used,packet.data(),packet.size(),&n);
            require(used&&used<=input.size(),"ABI progress");
            require((status==0&&!n)||(status==1&&n&&n<=packet.size()),"ABI packet");
            if(n)digest.push(std::span(packet).first(n));
            input=input.subspan(used);
        }
    };
    return measure(feed,digest,pcm,1920*channels,chunk);
}
void cases(){
    for(unsigned channels:{1u,2u})for(unsigned fragment:{1u,137u,8u}){
        auto frame=1920u*channels,chunk=fragment==137?137u:fragment*frame;
        std::vector<std::uint8_t> pcm((warmup+measured)*frame);
        std::uint32_t random=7819;
        for(auto& c:pcm){random^=random<<13;random^=random>>17;random^=random<<5;c=static_cast<std::uint8_t>(random);}
        (void)graph(pcm,channels,chunk);(void)abi(pcm,channels,chunk);
        std::optional<Digest> ref;
        for(bool direct:{false,true,true,false,true,false,false,true}){
            auto s=direct?abi(pcm,channels,chunk):graph(pcm,channels,chunk);
            if(!ref)ref=s.digest;
            require(s.digest==*ref,"matched packet boundaries and digest");
            std::cout<<"MSSV_NATIVE_OPUS_BOUNDARY_SAMPLE path="<<(direct?"abi":"graph")
                <<" channels="<<channels<<" chunk_bytes="<<chunk<<" frames="<<s.digest.count
                <<" packet_bytes="<<s.digest.bytes<<" digest="<<std::hex<<s.digest.hash<<std::dec
                <<" elapsed_us="<<s.elapsed_us<<" thread_cpu_us="<<s.cpu_us<<"\n";
        }
    }
}
}
int main(){
    auto* opt=std::getenv("MSSV_BENCH_OPUS_BOUNDARY");
    if(!opt||std::string_view(opt)!="1")return 77;
    try{require(mssv_opus_abi_version()==1&&mssv_opus_codec_version_string(),"ABI version");cases();return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
