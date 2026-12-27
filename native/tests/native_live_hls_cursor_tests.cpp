// Licensed under OSL-3.0. R125 deterministic rolling playlist fixture.
#include "mssv/native_live_hls_cursor.h"
#include <cassert>
using H=mssv::audio::NativeLiveHlsManifest;
using C=mssv::audio::NativeLiveHlsCursor;
int main(){
    constexpr std::string_view root="https://audio.example/live/index.m3u8";
    auto h=H::admit(root,"audio.example","93.184.216.34");assert(h);
    const auto window=[&](unsigned first,unsigned count,bool end=false,unsigned disc=0){
        std::string s="#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:"+std::to_string(first)+
            "\n#EXT-X-DISCONTINUITY-SEQUENCE:"+std::to_string(disc)+"\n";
        for(unsigned i=0;i<count;++i)s+="#EXTINF:5,\n"+std::to_string(first+i)+".ts\n";
        if(end)s+="#EXT-X-ENDLIST\n";
        auto p=h->parse(root,s);assert(p);return std::move(*p);
    };
    H::Playlist master;
    master.variants={{"z",64000},{"a",64000},{"hi",128000}};
    assert(!C::select_variant(master,63999)&&C::select_variant(master,64000)==1&&C::select_variant(master,128000)==2);
    C c;
    assert(c.apply(window(100,5))==C::Update::accepted);
    auto a=c.begin();assert(a&&a->sequence==102&&c.segment(*a)->sequence==102);
    assert(!c.begin()&&c.apply(window(101,5))==C::Update::busy);
    assert(c.abandon(*a));
    auto b=c.begin();assert(b&&b->sequence==102&&b->id!=a->id);
    assert(!c.accept(*a)&&!c.abandon(*a)&&!c.segment(*a)&&c.accept(*b));
    assert(c.apply(window(99,5))==C::Update::stale);
    assert(c.apply(window(104,4))==C::Update::gap);
    auto changed=window(101,5);changed.segments[1].url+="x";
    assert(c.apply(std::move(changed))==C::Update::conflict);
    assert(c.apply(window(101,5))==C::Update::accepted);
    assert(c.apply(window(101,5))==C::Update::unchanged);
    for(unsigned seq=103;seq<=105;++seq){auto t=c.begin();assert(t&&t->sequence==seq&&c.accept(*t));}
    assert(c.waiting_for_reload()&&!c.finished()&&!c.begin());
    assert(c.apply(window(106,2,false,2))==C::Update::conflict);
    assert(c.apply(window(106,2,false,1))==C::Update::accepted);
    auto t=c.begin();assert(t&&c.segment(*t)->discontinuity==1&&c.accept(*t));
    assert(c.apply(window(106,2,true,1))==C::Update::accepted);
    t=c.begin();assert(t&&t->sequence==107&&c.accept(*t));
    assert(c.finished()&&!c.waiting_for_reload()&&c.apply(window(108,2))==C::Update::closed);
    C vod;assert(vod.apply(window(1,5,true))==C::Update::accepted);
    t=vod.begin();assert(t&&t->sequence==1);vod.cancel();
    assert(!vod.accept(*t)&&!vod.segment(*t)&&!vod.begin()&&!vod.finished()&&vod.apply(window(1,5))==C::Update::closed);
}
