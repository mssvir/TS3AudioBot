// Licensed under OSL-3.0. R125 bounded segment custody fixtures.
#include "mssv/native_live_hls_payload.h"
#include <cassert>
using P=mssv::audio::NativeLiveHlsPayload;
using K=P::Kind;
using E=P::E;
using namespace std::chrono_literals;
int main(){
    std::stop_source stop;
    const auto deadline=[](){return P::Clock::now()+3s;};
    const auto box=[](std::string_view type,std::string_view payload){
        const auto n=static_cast<unsigned>(8+payload.size());
        std::string out{static_cast<char>(n>>24),static_cast<char>(n>>16),static_cast<char>(n>>8),static_cast<char>(n)};
        out+=type;out+=payload;return out;
    };
    const auto check=[&](K kind,std::string_view bytes,std::string_view mime){
        P p(kind);const auto limit=deadline();
        for(std::size_t offset=0;offset<bytes.size();){
            const auto n=std::min<std::size_t>(137,bytes.size()-offset);
            assert(p.append({bytes.data()+offset,n},stop.get_token(),limit));offset+=n;
        }
        auto r=p.finish(mime,stop.get_token(),limit);assert(r.ok()&&r.bytes==bytes.size()&&r.kind==kind);
        assert((fcntl(r.input.get(),F_GETFL)&O_ACCMODE)==O_RDONLY);
        assert((fcntl(r.input.get(),F_GET_SEALS)&(F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK))==(F_SEAL_WRITE|F_SEAL_GROW|F_SEAL_SHRINK));
        std::string readback(bytes.size(),'\0');
        assert(read(r.input.get(),readback.data(),readback.size())==static_cast<ssize_t>(bytes.size())&&readback==bytes);
        assert(!p.finish(mime,stop.get_token(),limit).ok());
    };
    std::string ts(188*3,'a');ts[0]=ts[188]=ts[376]=0x47;
    check(K::mpeg_ts,ts,"video/mp2t");
    const auto init=box("ftyp","isom0000")+box("moov","test");
    const auto fragment=box("styp","msdh0000")+box("moof","test")+box("mdat",std::string(512,'b'));
    check(K::mp4_init,init,"audio/mp4");
    check(K::mp4_fragment,fragment,"video/iso.segment");
    check(K::mp4_fragment,box("moof","test")+box("mdat","x")+box("moof","test")+box("mdat","y"),"audio/mp4");
    const auto rejected=[&](K kind,std::string_view bytes,std::string_view mime){
        P p(kind);const auto limit=deadline();
        if(p.append({bytes.data(),bytes.size()},stop.get_token(),limit))assert(!p.finish(mime,stop.get_token(),limit).ok());
        else assert(p.error()!=E::none);
    };
    rejected(K::mpeg_ts,ts.substr(0,ts.size()-1),"video/mp2t");
    auto bad=ts;bad[188]='x';rejected(K::mpeg_ts,bad,"video/mp2t");
    rejected(K::mpeg_ts,ts,"audio/mp4");
    rejected(K::mp4_init,box("moov","test"),"audio/mp4");
    rejected(K::mp4_init,init+box("mdat","x"),"audio/mp4");
    rejected(K::mp4_fragment,fragment.substr(0,fragment.size()-1),"audio/mp4");
    rejected(K::mp4_fragment,box("mdat","x"),"audio/mp4");
    rejected(K::mp4_fragment,box("moof","test"),"audio/mp4");
    rejected(K::mp4_fragment,box("moof","test")+box("uuid","bad")+box("mdat","x"),"audio/mp4");
    std::string oversized(P::init_cap+1,'x');
    P cap(K::mp4_init);assert(!cap.append({oversized.data(),oversized.size()},stop.get_token(),deadline())&&cap.error()==E::too_large);
    P expired(K::mpeg_ts);assert(!expired.append({ts.data(),ts.size()},stop.get_token(),P::Clock::now())&&expired.error()==E::timeout);
    P cancelled(K::mpeg_ts);assert(cancelled.append({ts.data(),188},stop.get_token(),deadline()));
    stop.request_stop();assert(!cancelled.finish("video/mp2t",stop.get_token(),deadline()).ok()&&cancelled.error()==E::cancelled);
}
