// Licensed under OSL-3.0. Offline ICY ingress and real nonblocking pipe.
#include "mssv/native_icy_ingress.h"
#include "mssv/native_icy_transport.h"
#include <cassert>
#include <string>
#include <vector>
using namespace mssv;
using namespace std::chrono_literals;
namespace {
using Ingress=NativeIcyIngress;
using S=Ingress::State;
using D=Ingress::Drain;
constexpr Ingress::Generation generation=7;
struct Decoder {
    IcyDecoderInput input;
    explicit Decoder(int fd,unsigned interval):input(fd,interval){}
    auto flush_icy()noexcept{return input.flush();}
    auto finish_icy()noexcept{return input.finish();}
    auto feed_icy(std::span<const std::uint8_t> bytes,IcyDecoderInput::Metadata meta,void* ctx)noexcept
    {return input.feed(bytes,meta,ctx);}
};
void headers(Ingress& in,Ingress::Time now){
    assert(in.on_header(generation,"HTTP/1.1 200 OK\r\n",now));
    assert(in.on_header(generation,"Content-Type: audio/mpeg\r\n",now));
    assert(in.on_header(generation,"ICY-MetaInt: 4\r\n",now));
    assert(in.on_header(generation,"\r\n",now)&&in.interval()==4);
}
void fragmented(){
    const auto now=Ingress::Clock::now();
    Ingress in(generation,now);
    headers(in,now);
    int fds[2];assert(pipe(fds)==0);
    Decoder decoder(fds[1],*in.interval());
    const std::string first="abcd";
    const std::string meta="StreamTitle='x';";
    assert(meta.size()==16);
    std::vector<std::uint8_t> wire(first.begin(),first.end());
    wire.push_back(1);wire.insert(wire.end(),meta.begin(),meta.end());
    wire.insert(wire.end(),{'e','f','g','h',0});
    for(auto byte:wire){
        assert(in.on_body(generation,std::span(&byte,1),now)==1);
        assert(in.drain(generation,decoder,now)==D::progress);
    }
    assert(std::string_view(reinterpret_cast<const char*>(in.metadata().data()),in.metadata().size())==meta);
    assert(in.complete(generation,true)&&in.drain(generation,decoder,now)==D::ended);
    char out[16]{};
    assert(read(fds[0],out,sizeof out)==8&&std::string_view(out,8)=="abcdefgh");
    assert(read(fds[0],out,sizeof out)==0);
    close(fds[0]);
}
void limits(){
    const auto now=Ingress::Clock::now();
    for(auto status:{"HTTP/1.1 302 Found\r\n","HTTP/1.1 401 Unauthorized\r\n","ICY 200 OK\r\n"}){
        Ingress in(generation,now);assert(!in.on_header(generation,status,now)&&in.state()==S::failed);
    }
    for(auto invalid:{"icy-metaint: 0\r\n","icy-metaint: 1048577\r\n","icy-metaint: -1\r\n",
        "Content-Type: text/html\r\n","Content-Encoding: gzip\r\n"," folded: x\r\n"}){
        Ingress in(generation,now);assert(in.on_header(generation,"HTTP/1.1 200 OK\r\n",now));
        assert(!in.on_header(generation,invalid,now)&&in.state()==S::failed);
    }
    {
        Ingress in(generation,now);
        assert(in.on_header(generation,"HTTP/1.1 200 OK\r\n",now));
        assert(in.on_header(generation,"icy-metaint: 4\r\n",now));
        assert(!in.on_header(generation,"ICY-METAINT: 4\r\n",now));
    }
    {
        Ingress in(generation,now);
        assert(in.on_header(generation,"HTTP/1.1 200 OK\r\n",now));
        assert(!in.on_header(generation,"\r\n",now));
    }
    {
        Ingress in(generation,now);headers(in,now);
        assert(!in.check_timeout(generation+1,now+20s)&&in.state()==S::body);
        assert(!in.check_timeout(generation,now+15s)&&in.state()==S::failed);
    }
}
void backpressure(){
    const auto now=Ingress::Clock::now();
    Ingress in(generation,now);headers(in,now);
    std::array<std::uint8_t,Ingress::max_chunk> wire{};
    // 4 audio bytes + a zero-length metadata marker per frame.
    for(std::size_t i=0;i<wire.size();++i)wire[i]=i%5==4?0:1;
    assert(in.on_body(generation,wire,now)==wire.size());
    assert(in.on_body(generation,wire,now)==wire.size());
    assert(in.buffered()==Ingress::capacity);
    assert(in.on_body(generation,wire,now)==CURL_WRITEFUNC_PAUSE&&in.paused());
    assert(in.buffered()==Ingress::capacity&&!in.take_resume(generation,now));
    assert(in.on_body(generation+1,wire,now)==0&&in.state()==S::body);
    int fds[2];assert(pipe(fds)==0);
    Decoder decoder(fds[1],4);
    const int flags=fcntl(fds[0],F_GETFL);
    assert(flags>=0&&fcntl(fds[0],F_SETFL,flags|O_NONBLOCK)==0);
    std::array<char,8192> out{};
    for(int i=0;i<4;++i){
        assert(in.drain(generation,decoder,now)==D::progress);
        while(read(fds[0],out.data(),out.size())>0){}
    }
    assert(in.buffered()==Ingress::max_chunk&&in.take_resume(generation,now));
    assert(in.on_body(generation,wire,now)==wire.size()&&in.buffered()==Ingress::capacity);
    in.abort(generation+1);assert(in.state()==S::body);
    in.abort(generation);assert(in.state()==S::failed&&in.buffered()==0&&in.metadata().empty());
    close(fds[0]);
}
void truncated(){
    const auto now=Ingress::Clock::now();
    Ingress in(generation,now);headers(in,now);
    int fds[2];assert(pipe(fds)==0);Decoder decoder(fds[1],4);
    const std::uint8_t bytes[]{1,2,3,4,1,5};
    assert(in.on_body(generation,bytes,now)==sizeof bytes&&in.complete(generation,true));
    assert(in.drain(generation,decoder,now)==D::progress);
    assert(in.drain(generation,decoder,now)==D::failed);
    close(fds[0]);
}
}
int main(){
    using Transport=NativeIcyTransport;
    assert(Transport::admit_profile("icy https://audio.example/live.mp3 audio.example 93.184.216.34"));
    assert(!Transport::admit_profile("icy https://audio.example/live.ogg audio.example 93.184.216.34"));
    assert(!Transport::admit_profile("icy https://audio.example/live.mp3 audio.example 127.0.0.1"));
    const auto now=Transport::Clock::now();
    Transport inactive(1,now);
    int wait=1000;auto round=inactive.prepare(now,wait);
    assert(round.count==0&&round.generation==1&&wait==1000);
    inactive.dispatch(round,now); // No easy handle; no network access.
    fragmented();limits();backpressure();truncated();
}
