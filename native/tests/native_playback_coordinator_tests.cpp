// Source fixture for native graph/manager/history publication.
#include "mssv/native_playback_coordinator.h"
#include "mssv/native_local_playback_commands.h"
#include <cassert>
#include <cstdlib>
using namespace mssv;
using PlaybackQueue=ts::ConnectionWorkQueue<1,1,1,2,2>;
using PlaybackLifecycle=ts::NativeBotLifecycle<PlaybackQueue,PlaybackReactor<NativePlaybackSession,1>,1>;
template class mssv::ts::NativeTransportPlayback<PlaybackLifecycle>;
template class mssv::ts::NativeLocalPlaybackCommands<PlaybackLifecycle>;

namespace {
using M=NativePlayManager;
using O=M::Outcome;
struct Directory{
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");if(!tmp||tmp[0]!='/')tmp="/tmp";
        path=std::string(tmp)+"/mssv-playback-coordinator-XXXXXX";
        assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){
        (void)unlinkat(fd,"native-documents.v1.json",0);
        (void)unlinkat(fd,".native-documents.v1.json.native-next",0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
};
struct SourceState {
    unsigned destroyed=0;
    audio::PlayerSource::EndHandler end;
    audio::PlayerSource::UpdateHandler update;
};
struct Source final:audio::PlayerSource {
    SourceState& state;
    explicit Source(SourceState& s):state(s){}
    ~Source()override{++state.destroyed;}
    audio::Read read(std::span<std::uint8_t>)override{return {};}
    std::optional<ResourceTicks> length()const noexcept override{return {};}
    std::optional<ResourceTicks> position()const noexcept override{return {};}
    bool seek(ResourceTicks)override{return false;}
    void set_end_handler(EndHandler f)override{state.end=std::move(f);}
    void set_update_handler(UpdateHandler f)override{state.update=std::move(f);}
};
NativePlaylistItem item(ResourceText name){return {{name,name,u"fixture",{}},{}};}
std::unique_ptr<audio::PlayerSource> source(SourceState& state){return std::make_unique<Source>(state);}
void fixture(){
    Directory dir;
    NativeDbStore db(dir.fd);assert(db.open(true)==NativeConfigIo::ok);
    NativeHistoryStore history(db,"bot1",32);
    SourceState first,late,second,failed,third;
    NativePlaylistManager queue;M manager(queue);NativeGraphPlayer graph;
    assert(graph.ready());
    NativePlaybackCoordinator owner(manager,graph,&history);
    NativeInvokerData invoker{ts::catalog::Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="}};
    auto start=[&](ResourceText name,std::uint64_t now){
        auto i=item(std::move(name));assert(manager.play_items(invoker,std::span(&i,1))==O::accepted);
        NativePlayResource r{};r.resource=i.resource;r.play_uri=u"https://example.invalid/test";
        assert(manager.resolved(manager.ticket(),r)==O::accepted);
        auto job=owner.begin(manager.ticket(),now);assert(job);return *job;
    };
    auto a=start(u"first",0);auto x=source(first);
    auto published=owner.complete(a,x,0,1);
    assert(published.published&&published.history_status==NativeConfigIo::ok&&!x);
    assert(owner.complete(a,x,0,1).outcome==O::stale);
    assert(history.snapshot()->find_id(1)->play_count==1);
    assert(owner.after(a.play)==O::accepted);
    auto stale=start(u"late",1);auto y=source(late);
    auto next=start(u"second",2);auto z=source(second);
    assert(first.destroyed==0&&graph.attachment());
    assert(owner.complete(stale,y,2,2).outcome==O::stale&&y);
    y.reset();assert(late.destroyed==1);
    auto old_end=first.end;
    assert(owner.complete(next,z,2,3).published&&first.destroyed==1);
    old_end();assert(!owner.events(2));
    second.update({ResourceText(u"new title"),{}});
    assert(!owner.events(2)&&manager.current()->resource_data().title==u"new title");
    second.end();assert(!owner.events(2)); // hook still running
    assert(owner.after(next.play)==O::accepted);
    auto end=owner.events(3);assert(end&&!manager.playing()&&second.destroyed==1);
    assert(owner.end_hook(*end)==O::empty&&!manager.playing());
    assert(history.snapshot()->size()==2);
    auto bad=start(u"failed",4);auto old_ticket=bad.play;
    assert(owner.failed(bad,4)==O::accepted&&manager.ticket()!=old_ticket);
    auto rejected=source(failed);assert(owner.complete(bad,rejected,4,4).outcome==O::stale&&rejected);
    rejected.reset();
    auto final=start(u"third",5);auto p=source(third);
    assert(native_config_io_detail::write_file(dir.fd,".native-documents.v1.json.native-next","fixture",false)==NativeConfigIo::ok);
    published=owner.complete(final,p,5,5);
    assert(published.published&&published.history_status==NativeConfigIo::io_error&&manager.playing());
    assert(history.snapshot()->size()==2);
    assert(owner.complete(final,p,5,5).outcome==O::stale);
    assert(unlinkat(dir.fd,".native-documents.v1.json.native-next",0)==0);
    NativeCommandDispatcher d;assert(native_register_playback_stop(d,owner,[]{return std::uint64_t{6};}));d.seal();
    NativeCommandContext ctx;ctx.authorize=[](auto){return false;};
    assert(!d.execute(u"!stop",ctx).ok()&&manager.playing());
    ctx.authorize=[](auto){return true;};assert(d.execute(u"!stop",ctx).ok()&&!manager.playing()&&third.destroyed==1);
    assert(owner.after(final.play)==O::stale&&graph.paused());
}
}
int main(){fixture();}
