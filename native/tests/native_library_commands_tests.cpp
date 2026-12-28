// Source fixtures: real directory-backed playlist and history command dispatch.
#include "mssv/native_library_commands.h"
#include "mssv/native_web_api.h"
#include <cassert>
#include <cstdlib>
using namespace mssv;
namespace {
using I=NativeConfigIo;
struct Directory{
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");if(!tmp||tmp[0]!='/')tmp="/tmp";
        path=std::string(tmp)+"/mssv-library-XXXXXX";
        assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){
        auto files=native_config_io_detail::entries(fd);
        if(files)for(auto& file:*files)(void)unlinkat(fd,file.c_str(),0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
};
NativePlaylistItem item(std::u16string name){return {{name,name,u"media",{}},{}};}
ResourceText lower(std::u16string_view s){
    ResourceText out(s);for(auto& c:out)if(c>=u'A'&&c<=u'Z')c+=u'a'-u'A';return out;
}
void fixture(){
    Directory lists,dbdir;
    NativeDbStore db(dbdir.fd);assert(db.open(true)==I::ok);
    NativeHistoryStore history(db,"bot1",32);
    auto logged=history.log({item(u"First").resource,u"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},1,false);
    assert(logged.status==I::ok&&logged.entry->id==1);
    {
        NativePlaylistStore store(lists.fd);assert(store.ready());
        NativePlaylistStore competitor(lists.fd);assert(!competitor.ready());
        assert(store.create("alpha",u"Alpha")==I::ok&&store.create("alpha",u"overwrite")==I::exists);
        assert(store.create("../escape",u"bad")==I::invalid);
        assert(store.edit("alpha",[](auto& p){
            if(p.add(item(u"first"))!=PlaylistEdit::ok||p.add(item(u"second"))!=PlaylistEdit::ok)return I::invalid;
            return I::ok;
        })==I::ok);
        assert(store.create("beta",u"Beta")==I::ok&&store.merge("beta","alpha")==I::ok);
        assert(symlinkat("alpha",lists.fd,"link")==0);
        assert(!store.read("link").list&&store.erase("link")!=I::ok);
        assert(unlinkat(lists.fd,"link",0)==0);
        assert(native_config_io_detail::write_file(lists.fd,".alpha.native-next","fixture",false)==I::ok);
        assert(store.edit("alpha",[](auto& p){p.clear();return I::ok;})==I::io_error);
        assert(store.read("alpha").list->size()==2);
        assert(unlinkat(lists.fd,".alpha.native-next",0)==0);
    }
    {
        NativePlaylistStore store(lists.fd);assert(store.ready()&&store.read("beta").list->size()==2);
        NativePlaylistManager queue;NativePlayManager play(queue);
        NativeCommandDispatcher d;assert(native_register_library_commands(d,store,queue,history,play,lower));d.seal();
        NativeCommandContext ctx;ctx.origin=NativeCommandContext::Origin::teamspeak;
        ctx.invoker_uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";ctx.filter=CommandFilter::exact;ctx.authorize=[](auto){return true;};
        auto call=[&](std::u16string_view cmd){ctx.remaining_complexity=128;return d.execute(cmd,ctx);};
        assert(call(u"!list item move alpha 0 1").ok());
        assert(store.read("alpha").list->at(0).resource.resource_id==u"second");
        assert(call(u"!list item name alpha 0 \"Second song\"").ok());
        auto r=call(u"!list show alpha 0 1");
        assert(r.ok()&&r.text()->find(u"Second song")!=std::u16string_view::npos);
        auto raw=std::get<NativeStructuredResult>(r.value).raw;
        auto& items=std::get<NativeJson::Array>(raw.member("Items")->value);
        assert(items.size()==1&&items[0].member("Title")&&items[0].member("AudioType")&&items[0].member("Link")&&!items[0].member("resid"));
        assert(!call(u"!list delete alpha").ok()&&!call(u"!history delete 1").ok());
        assert(call(u"!list play alpha 1").ok()&&play.request()&&play.request()->item.resource.resource_id==u"first");
        assert(play.request()->invoker.client_uid.value==*ctx.invoker_uid);
        auto ticket=play.ticket();assert(!call(u"!jump 9").ok()&&play.ticket()==ticket);
        assert(call(u"!jump @-1").ok()&&play.request()->item.resource.resource_id==u"second");
        assert(call(u"!next").ok()&&play.request()->item.resource.resource_id==u"first");
        r=call(u"!history title first");assert(r.ok()&&std::get<NativeJson::Array>(std::get<NativeStructuredResult>(r.value).raw.value).size()==1);
        r=call(u"!history id 1");
        assert(r.ok()&&std::get<NativeStructuredResult>(r.value).raw.member("Timestamp"));
        assert(std::get<std::int64_t>(call(u"!history id last").value)==1);
        assert(std::get<std::int64_t>(call(u"!history id next").value)==2);
        assert(call(u"!history last").ok()&&play.request()->item.resource.resource_id==u"First");
        assert(call(u"!history play 1").ok()&&play.request()->item.resource.resource_id==u"First");
        using library_command_detail::utc_timestamp;
        assert(utc_timestamp(0)=="0001-01-01T00:00:00Z");
        assert(utc_timestamp(621355968000000001LL)=="1970-01-01T00:00:00.0000001Z");
        assert(utc_timestamp(3155378975999999999LL)=="9999-12-31T23:59:59.9999999Z");
        assert(!utc_timestamp(-1));
        ctx.authorize=[](auto right){return right!=u"cmd.history.rename";};
        assert(!call(u"!history rename 1 Changed").ok()&&history.snapshot()->find_id(1)->resource.title==u"First");
        ctx.authorize=[](auto){return true;};
        NativeWebApi api(d);
        auto response=api.execute("/api/list/show/alpha/0/1",{},true,true,nullptr,nullptr,"127.0.0.1","","",128,
            CommandFilter::exact,[](const auto&,auto){return true;});
        assert(response.status==200);
        auto body=NativeJsonParser::parse(response.body);assert(body&&body->member("Items")&&!body->member("Value"));
        response=api.execute("/api/history/delete/1",{},true,true,nullptr,nullptr,"127.0.0.1","","",128,
            CommandFilter::exact,[](const auto&,auto){return false;});
        assert(response.status==403&&history.snapshot()->find_id(1));
        ctx.origin=NativeCommandContext::Origin::api;
        assert(call(u"!history rename 1 Changed").ok()&&call(u"!history delete 1").ok());
        assert(call(u"!list delete alpha").ok()&&!store.read("alpha").list);
        assert(store.read("beta").list->size()==2);
    }
}
}
int main(){fixture();}
