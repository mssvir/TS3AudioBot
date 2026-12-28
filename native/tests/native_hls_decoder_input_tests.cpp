// Licensed under OSL-3.0. R125 decoder stdin descriptor fixtures.
#include "mssv/hls_decoder_input.h"
#include "mssv/native_live_hls_payload.h"
#include <cassert>
using D=mssv::HlsDecoderInput;
using P=mssv::audio::NativeLiveHlsPayload;
using namespace std::chrono_literals;
int main(){
    const auto seal=[](P::Kind kind,std::string_view bytes,std::string_view mime){
        P p(kind);std::stop_source s;auto deadline=P::Clock::now()+3s;
        assert(p.append({bytes.data(),bytes.size()},s.get_token(),deadline));
        auto r=p.finish(mime,s.get_token(),deadline);assert(r.ok());return std::move(r.input);
    };
    int pipefd[2];assert(pipe2(pipefd,O_CLOEXEC|O_NONBLOCK)==0);
    D::Descriptor reader(pipefd[0]),writer(pipefd[1]),empty;
    std::array<char,4096> filler{};std::size_t filled=0;
    for(;;){
        const auto n=write(writer.get(),filler.data(),filler.size());
        if(n<0){assert(errno==EAGAIN);break;}
        assert(n>0);filled+=static_cast<std::size_t>(n);
    }
    D input(std::move(writer),9,D::Format::mpegts,3);assert(input.valid());
    std::string ts(188*40,'x');for(std::size_t i=0;i<ts.size();i+=188)ts[i]=0x47;
    auto media=seal(P::Kind::mpeg_ts,ts,"video/mp2t");
    assert(input.stage(8,100,3,empty,media)==D::Stage::stale&&media);
    assert(input.stage(9,100,4,empty,media)==D::Stage::reset_required&&media);
    assert(input.stage(9,100,3,empty,media)==D::Stage::accepted&&!media&&input.writable_fd()>=0);
    assert(input.pump(8).state==D::State::stale);
    assert(input.pump(9).state==D::State::blocked&&input.finish(9).state==D::State::blocked);
    while(filled){auto n=read(reader.get(),filler.data(),std::min(filler.size(),filled));assert(n>0);filled-=static_cast<std::size_t>(n);}
    std::string output;
    for(unsigned i=0;i<32;++i){
        auto r=input.pump(9);
        assert(r.state==D::State::progress||r.state==D::State::segment_done||r.state==D::State::blocked);
        if(r.written){auto n=read(reader.get(),filler.data(),filler.size());assert(n>0);output.append(filler.data(),static_cast<std::size_t>(n));}
        if(r.state==D::State::segment_done)break;
    }
    assert(output==ts&&input.writable_fd()==-1);
    media=seal(P::Kind::mpeg_ts,ts,"video/mp2t");
    assert(input.stage(9,100,3,empty,media)==D::Stage::invalid&&media);
    assert(input.stage(9,101,3,empty,media)==D::Stage::accepted);
    reader.reset();assert(input.pump(9).state==D::State::failed&&!input.valid());
    assert(pipe2(pipefd,O_CLOEXEC|O_NONBLOCK)==0);
    D::Descriptor read_mp4(pipefd[0]);
    D mp4(D::Descriptor(pipefd[1]),10,D::Format::m4a,4);
    const auto box=[](std::string_view type,std::string_view payload){
        std::string b(4,'\0');b[3]=static_cast<char>(8+payload.size());b+=type;b+=payload;return b;
    };
    const auto init_bytes=box("ftyp","isom0000")+box("moov","test");
    const auto media_bytes=box("moof","test")+box("mdat","x");
    auto init=seal(P::Kind::mp4_init,init_bytes,"audio/mp4");
    media=seal(P::Kind::mp4_fragment,media_bytes,"audio/mp4");
    assert(mp4.stage(10,20,4,empty,media)==D::Stage::invalid&&media);
    assert(mp4.stage(10,20,4,init,media)==D::Stage::accepted&&!init&&!media);
    assert(mp4.pump(10).state==D::State::progress);
    assert(mp4.pump(10).state==D::State::segment_done);
    const auto n=read(read_mp4.get(),filler.data(),filler.size());
    assert(n==static_cast<ssize_t>(init_bytes.size()+media_bytes.size())&&
        std::string(filler.data(),static_cast<std::size_t>(n))==init_bytes+media_bytes);
    assert(mp4.finish(10).state==D::State::ended&&mp4.ended());
    assert(read(read_mp4.get(),filler.data(),filler.size())==0);
}
