// Licensed under OSL-3.0. Native deterministic command and stream lifecycle fixtures.
// No network, subprocess, scheduler shim, real audio sink or filesystem access.
#include "mssv/native_play_manager.h"
#include "mssv/native_graph_player.h"
#include "mssv/stream_generation.h"
#include "mssv/native_ffmpeg_producer_policy.h"
#include <cassert>
#include <array>
using namespace mssv;
namespace {
using M=NativePlayManager;using O=M::Outcome;
const auto invoker=NativeInvokerData::anonymous_user();
NativePlaylistItem item(ResourceText name){return {{name,name,u"fixture",{}},{}};}
NativePlayResource track(ResourceText name){
    NativePlayResource r{};r.resource=item(name).resource;
    r.play_uri=u"https://example.invalid/"+name+u".m3u8";return r;
}
M::Ticket begin(M& m,ResourceText name){
    auto i=item(std::move(name));
    assert(m.play_items(invoker,std::span(&i,1))==O::accepted);return m.ticket();
}
void start(M& m,M::Ticket t,ResourceText name,M::Ticket attachment,bool after=true){
    auto r=track(std::move(name));
    assert(m.resolved(t,r)==O::accepted&&m.before_completed(t)==O::accepted);
    assert(m.start_completed(t,attachment)==O::accepted);
    if(after)assert(m.after_completed(t)==O::accepted);
}
void current(M& m,std::u16string_view name){assert(m.current()&&m.current()->resource_data().resource_id==name);}
void commands(){
    NativePlaylistManager q;M m(q);
    auto old=begin(m,u"old"),next=begin(m,u"new");
    start(m,next,u"new",10);
    auto late=track(u"old");
    assert(m.resolved(old,late)==O::stale&&m.failed(old,false)==O::stale);
    current(m,u"new");assert(q.current_list().size()==1&&q.index()==0);
    old=begin(m,u"pending");assert(m.stop(true)==O::accepted);
    assert(m.resolved(old,late)==O::stale&&!m.playing());
    old=begin(m,u"before");assert(m.resolved(old,late)==O::accepted);
    next=begin(m,u"replacement");start(m,next,u"replacement",20);
    assert(m.before_completed(old)==O::stale);current(m,u"replacement");
    old=begin(m,u"bad");assert(m.resolved(old,late)==O::accepted&&m.before_completed(old)==O::accepted);
    assert(m.failed(old,true)==O::accepted&&!m.playing()); // retry owner, not a new decoder
    assert(m.stop(true)==O::accepted);
    old=begin(m,u"short");start(m,old,u"short",30,false);
    assert(m.natural_end(30)==O::accepted&&m.natural_end(30)==O::accepted&&!m.take_end());
    assert(m.after_completed(old)==O::accepted&&m.take_end()&&!m.take_end());
    auto end_ticket=m.ticket();next=begin(m,u"replacement2");start(m,next,u"replacement2",40);
    assert(m.end_hook_completed(end_ticket)==O::stale&&m.natural_end(30)==O::stale);
    current(m,u"replacement2");
    old=begin(m,u"short2");start(m,old,u"short2",50,false);
    assert(m.natural_end(50)==O::accepted);
    next=begin(m,u"replacement3");start(m,next,u"replacement3",60);
    assert(m.after_completed(old)==O::stale&&!m.take_end());
    current(m,u"replacement3");
    const std::array items{item(u"old0"),item(u"old1"),item(u"old2")};
    assert(m.play_items(invoker,items)==O::accepted&&m.move(invoker,PlaylistMove::next)==O::accepted);
    old=m.ticket();
    next=begin(m,u"final");start(m,next,u"final",70);
    assert(m.failed(old,false)==O::stale&&q.index()==0);current(m,u"final");
    assert(m.stop(false)==O::busy&&m.phase()==M::Phase::blocked&&!m.playing());
    auto candidate=item(u"blocked");assert(m.play_items(invoker,std::span(&candidate,1))==O::busy);
}
struct Counted {unsigned* retired;explicit Counted(unsigned& count):retired(&count){}~Counted(){++*retired;}};
void generations(){
    StreamGeneration gate;
    auto old=gate.begin();assert(old);
    auto replacement=gate.begin();assert(replacement&&gate.publish(*replacement));
    assert(!gate.publish(*old)&&!gate.complete(*old,true)&&!gate.complete(*old,false));
    assert(gate.complete(*replacement,true)&&!gate.complete(*replacement,true));
    auto next=gate.begin();assert(next&&!gate.current(*replacement)&&gate.stop(*next)&&!gate.publish(*next));
    unsigned retired=0;
    PlaybackSourceSlot<Counted> slot;
    auto pending=slot.begin();assert(pending);
    auto value=std::make_shared<Counted>(retired);assert(slot.publish(pending->pending,value));value.reset();
    auto captured=slot.current();assert(captured->value);
    auto replacing=slot.begin(captured);assert(replacing&&replacing->retired);
    auto new_value=std::make_shared<Counted>(retired);assert(slot.publish(replacing->pending,new_value));new_value.reset();
    assert(!slot.is_current(captured)&&!slot.retire(captured));
    replacing->retired.reset();assert(retired==0); // captured reader still owns it
    captured.reset();assert(retired==1);
    auto active=slot.current();assert(slot.retire(active)&&!slot.retire(active));active.reset();assert(retired==2);
    pending=slot.begin();assert(pending);
    auto stop=slot.begin(pending->pending);assert(stop);
    auto stale=std::make_shared<Counted>(retired);
    assert(!slot.publish(pending->pending,stale)&&!slot.current()->value);
    stale.reset();assert(retired==3);
    using P=audio::FfmpegProducerPolicy;
    P::Track url{"synthetic",P::Kind::url,0,60000,false,false,0};
    assert(P::empty(url,true,true)==P::End::reconnect);url.tried_reconnect=true;
    assert(P::empty(url,true,true)==P::End::finished&&P::empty(url,false,true)==P::End::ignore);
}
struct SourceState {
    unsigned destroyed=0;
    audio::PlayerSource::EndHandler end;
    audio::PlayerSource::UpdateHandler update;
};
class CountedSource final:public audio::PlayerSource {
    SourceState& state_;
public:
    explicit CountedSource(SourceState& s):state_(s){}
    ~CountedSource()override{++state_.destroyed;}
    audio::Read read(std::span<std::uint8_t>)override{return {};}
    std::optional<ResourceTicks> length()const noexcept override{return {};}
    std::optional<ResourceTicks> position()const noexcept override{return {};}
    bool seek(ResourceTicks)override{return false;}
    void set_end_handler(EndHandler f)override{state_.end=std::move(f);}
    void set_update_handler(UpdateHandler f)override{state_.update=std::move(f);}
};
void graph(){
    SourceState old,stale,replacement,extra,pending;
    NativeGraphPlayer p;
    assert(p.ready()&&p.paused());
    auto source=[](SourceState& s)->std::unique_ptr<audio::PlayerSource>{return std::make_unique<CountedSource>(s);};
    auto t=p.begin_start(0);auto a=source(old);assert(t&&p.complete_start(t,a,0)&&!a);
    auto stale_end=old.end;auto stale_update=old.update;
    auto obsolete=p.begin_start(1);auto newer=p.begin_start(2);auto b=source(stale),c=source(replacement);
    assert(obsolete&&newer&&!p.complete_start(obsolete,b,2)&&b);
    b.reset();assert(stale.destroyed==1);
    assert(p.complete_start(newer,c,2)&&!c&&old.destroyed==1);
    stale_end();stale_update({ResourceText(u"obsolete"),{}});
    assert(!p.take_event());
    replacement.update({ResourceText(u"current"),{}});auto event=p.take_event();
    assert(event&&event->type==NativeGraphPlayer::Event::Type::update&&event->info.title==u"current");
    replacement.end();assert(p.take_event()->type==NativeGraphPlayer::Event::Type::end);
    auto d=source(extra);assert(p.mix_once(d,3)&&!d);
    assert(p.stop(4)&&replacement.destroyed==1&&extra.destroyed==0&&!p.paused());
    auto pending_ticket=p.begin_start(5);auto e=source(pending);
    p.dispose();p.dispose();
    assert(!p.ready()&&p.paused()&&extra.destroyed==1&&!p.complete_start(pending_ticket,e,6)&&e);
    assert(!p.begin_start(6));e.reset();assert(pending.destroyed==1);
}
}
int main(){commands();generations();graph();}
