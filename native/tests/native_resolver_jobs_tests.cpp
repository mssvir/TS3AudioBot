// Source fixtures for real bounded shared workers and owner-side commands.
#include "mssv/native_media_command_owner.h"
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <poll.h>
using namespace mssv;
using namespace std::chrono_literals;
namespace {
using Jobs=NativeResolverJobs<1,4>;
using Owner=NativeMediaCommandOwner<Jobs>;
struct Directory{
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");if(!tmp||tmp[0]!='/')tmp="/tmp";
        path=std::string(tmp)+"/mssv-resolver-jobs-XXXXXX";assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){
        auto files=native_config_io_detail::entries(fd);
        if(files)for(auto& f:*files)(void)unlinkat(fd,f.c_str(),0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
};
struct Fixture{
    std::atomic<unsigned> retired=0,entered=0;
    std::atomic<bool> wait=false,release=false;
    static bool retire(void* p,NativePlayResource&& resource)noexcept{
        assert(resource.temporary_file&&resource.temporary_file_path==u"fixture-scratch");
        ++static_cast<Fixture*>(p)->retired;return true;
    }
};
NativeAudioResource item(std::u16string_view id){return {ResourceText(id),ResourceText(id),u"fixture",{}};}
std::shared_ptr<const NativeResourceResolver> resolver(Fixture& f){
    auto r=std::make_shared<NativeResourceResolver>();
    NativeResolver p;p.resolver_for=u"fixture";
    p.match_resource=p.match_playlist=[](const auto&,auto){return NativeMatchCertainty::always;};
    p.resource=[&f](const NativeResolveContext& c,std::u16string_view id){
        ++f.entered;
        while(f.wait&&!f.release&&!c.cancelled())std::this_thread::sleep_for(1ms);
        NativePlayResource play{};play.resource=item(id);play.play_uri=u"https://example.invalid/audio";
        if(id==u"temporary"){play.temporary_file=true;play.temporary_file_path=u"fixture-scratch";}
        return NativeResolveResult<NativePlayResource>::success(std::move(play));
    };
    p.by_id=[load=p.resource](const auto& c,const auto& r){return load(c,r.resource_id);};
    p.playlist=[](const auto&,auto){
        NativePlaylist list;list.set_title(u"Fixture");assert(list.add({item(u"one"),{}})==PlaylistEdit::ok);
        return NativeResolveResult<NativePlaylist>::success(std::move(list));
    };
    assert(r->add(std::move(p)));r->seal();return r;
}
Jobs::Result take(Jobs& jobs){
    auto end=Jobs::Clock::now()+3s;
    while(Jobs::Clock::now()<end){
        assert(jobs.drain_wake());
        if(auto r=jobs.take())return std::move(*r);
        pollfd fd{jobs.fd(),POLLIN,0};(void)poll(&fd,1,20);
    }
    std::abort();
}
void fixture(){
    Directory dir;Fixture f;Jobs jobs(resolver(f),Fixture::retire,&f);
    NativePlaylistStore store(dir.fd);assert(store.ready());
    NativePlaylistManager queue;NativePlayManager play(queue);
    bool authorized=true;
    Owner owner(jobs,play,store,11,[](auto){return true;},[&](const auto&,auto){return authorized;});
    NativeCommandDispatcher d;assert(native_register_media_commands(d,owner));d.seal();
    NativeCommandContext ctx;ctx.origin=NativeCommandContext::Origin::teamspeak;
    ctx.invoker_uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";ctx.authorize=[](auto){return true;};
    auto call=[&](auto s){ctx.remaining_complexity=128;return d.execute(s,ctx);};
    assert(call(u"!play track @0:01").ok()&&owner.busy()&&!play.request());
    assert(!call(u"!add second").ok());
    auto r=take(jobs);assert(r.route==11&&r.ok());
    assert(owner.apply(std::move(r))==Owner::Completion::applied&&play.candidate());
    assert(play.candidate()->resource_data().resource_id==u"track");
    assert(play.candidate()->play_info()->resource_owner_uid==u"AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(play.candidate()->play_info()->start_offset->count()==10000000);
    assert(play.stop(true)==NativePlayManager::Outcome::accepted);
    assert(call(u"!list import alpha url").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::applied&&store.read("alpha").list->size()==1);
    assert(call(u"!list add alpha temporary").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::applied&&f.retired==1&&store.read("alpha").list->size()==2);
    assert(call(u"!play temporary").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::resolve_failed&&f.retired==2);
    assert(call(u"!list insert alpha 0 third").ok());
    assert(store.edit("alpha",[](auto& l){l.set_title(u"New");return NativeConfigIo::ok;})==NativeConfigIo::ok);
    assert(owner.apply(take(jobs))==Owner::Completion::stale&&store.read("alpha").list->size()==2);
    assert(call(u"!play denied").ok());authorized=false;
    assert(owner.apply(take(jobs))==Owner::Completion::denied);authorized=true;
    assert(call(u"!play old").ok());assert(play.stop(true)==NativePlayManager::Outcome::accepted);
    assert(owner.apply(take(jobs))==Owner::Completion::stale);
    NativePlaylistItem queued{item(u"one"),{}};auto who=NativeInvokerData::anonymous_user();
    assert(play.play_items(who,std::span(&queued,1))==NativePlayManager::Outcome::accepted);
    assert(owner.pump()&&owner.apply(take(jobs))==Owner::Completion::applied&&play.candidate());
    f.wait=true;
    Jobs::Request req;req.route=22;req.link=u"temporary";req.admit=[](auto){return true;};req.deadline=Jobs::Clock::now()+3s;
    auto before=f.entered.load();auto token=jobs.submit(std::move(req));assert(token);
    auto end=Jobs::Clock::now()+2s;
    while(f.entered==before&&Jobs::Clock::now()<end)std::this_thread::sleep_for(1ms);
    assert(f.entered>before&&!jobs.cancel(*token,11)&&jobs.cancel(*token,22));
    r=take(jobs);assert(r.route==22&&r.error==NativeResolveError::cancelled&&f.retired==3);
    owner.retire();jobs.shutdown();assert(!jobs.cleanup_failed());
}
}
int main(){fixture();}
