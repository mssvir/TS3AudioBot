// Licensed under OSL-3.0. R125 virtual-time HLS schedule fixtures.
#include "mssv/native_live_hls_schedule.h"
#include <cassert>
using S=mssv::audio::NativeLiveHlsSchedule;
int main(){
    const auto make=[](){return S::admit("https://audio.example/live/root.m3u8","audio.example","93.184.216.34",7,128000,100);};
    constexpr std::string_view master="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=128000\nhi.m3u8\n";
    constexpr std::string_view live="#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:20\n#EXTINF:4,\na.ts\n";
    const std::string end=std::string(live)+"#EXT-X-ENDLIST\n";
    auto s=make();assert(s&&s->ready(100)==S::Kind::manifest);
    auto j=s->begin(100);assert(j&&j->kind==S::Kind::manifest&&j->deadline==10100&&!s->begin(101));
    auto root=j->token;
    assert(s->complete_manifest(root,200,master));
    j=s->begin(200);assert(j&&j->url=="https://audio.example/live/hi.m3u8"&&j->token!=root);
    assert(!s->complete_manifest(root,201,live)&&s->complete_manifest(j->token,300,live));
    j=s->begin(300);assert(j&&j->kind==S::Kind::segment&&j->segment&&j->segment->sequence==20);
    const auto old=j->token;
    assert(s->fail_job(old,400,S::Failure::network)&&s->next_wake(400)==900&&!s->begin(899));
    j=s->begin(900);assert(j&&j->segment&&j->segment->sequence==20&&j->token!=old);
    assert(!s->complete_segment(old,901)&&!s->complete_segment(j->token,901));
    assert(!s->segment_ready(old,901)&&s->segment_ready(j->token,950));
    assert(!s->segment_ready(j->token,951)&&s->next_wake(951)==94950);
    assert(s->complete_segment(j->token,1000));
    assert(!s->ready(4199)&&s->next_wake(1000)==4200);
    j=s->begin(4200);assert(j&&j->kind==S::Kind::manifest&&s->complete_manifest(j->token,4300,live));
    assert(s->next_wake(4300)==6200);
    j=s->begin(6200);assert(j&&s->complete_manifest(j->token,6300,end)&&s->state()==S::State::finished);
    assert(!s->next_wake(6300));
    auto timed=make();
    j=timed->begin(100);assert(j);
    assert(!timed->take_timeout(10099)&&timed->take_timeout(10100)==j->token);
    assert(!timed->next_wake(10100)&&!timed->take_timeout(10101)&&!timed->begin(10101));
    assert(timed->complete_manifest(j->token,10110,live)); // timeout, no body consumed
    assert(timed->next_wake(10110)==10610);
    j=timed->begin(10610);assert(j&&timed->fail_job(j->token,10620,S::Failure::http,503));
    j=timed->begin(11620);assert(j&&timed->fail_job(j->token,11630,S::Failure::network));
    assert(timed->state()==S::State::failed&&timed->error()==S::Failure::network&&!timed->begin(20000));
    auto denied=make();j=denied->begin(100);assert(j&&denied->fail_job(j->token,101,S::Failure::http,403));
    assert(denied->state()==S::State::failed);
    auto nested=make();j=nested->begin(100);assert(j&&nested->complete_manifest(j->token,101,master));
    j=nested->begin(101);assert(j&&nested->complete_manifest(j->token,102,master)&&nested->state()==S::State::failed);
    auto partial=make();j=partial->begin(100);assert(j&&partial->complete_manifest(j->token,101,live));
    j=partial->begin(101);assert(j&&partial->segment_ready(j->token,102));
    const auto delivery=partial->next_wake(102);assert(delivery&&*delivery==94102);
    assert(partial->take_timeout(*delivery)==j->token);
    assert(partial->fail_job(j->token,*delivery,S::Failure::timeout)&&partial->error()==S::Failure::partial);
    auto late=make();j=late->begin(100);assert(j&&late->complete_manifest(j->token,101,live));
    j=late->begin(101);assert(j&&!late->segment_ready(j->token,j->deadline));
    assert(late->state()==S::State::running&&late->next_wake(j->deadline)==j->deadline+500);
    auto delivered=make();j=delivered->begin(100);assert(j&&delivered->complete_manifest(j->token,101,live));
    j=delivered->begin(101);assert(j&&delivered->segment_ready(j->token,102));
    assert(delivered->fail_job(j->token,103,S::Failure::network)&&delivered->error()==S::Failure::partial);
    auto cancelled=make();j=cancelled->begin(100);assert(j);cancelled->cancel();
    assert(!cancelled->complete_manifest(j->token,101,live)&&!cancelled->begin(101)&&cancelled->state()==S::State::cancelled);
}
