// Source-only deterministic storage/credit fixtures. No production files.
#include "mssv/native_history_store.h"
#include "mssv/ranking_credit_module.h"
#include <cassert>
#include <cstdlib>
using namespace mssv;
using namespace mssv::ranking;
namespace {
using I=NativeConfigIo;
struct Directory{
    std::string path;int fd=-1;
    Directory(){
        const char* tmp=std::getenv("TMPDIR");if(!tmp||tmp[0]!='/')tmp="/tmp";
        path=std::string(tmp)+"/mssv-native-storage-XXXXXX";
        assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){
        for(auto n:{"native-documents.v1.json",".native-documents.v1.json.native-next"}) (void)unlinkat(fd,n,0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
    void block(){assert(native_config_io_detail::write_file(fd,".native-documents.v1.json.native-next","fixture",false)==I::ok);}
    void unblock(){assert(unlinkat(fd,".native-documents.v1.json.native-next",0)==0);}
};
NativeHistorySaveData song(ResourceText id,ResourceText title,ResourceText type,ResourceText uid){
    return {{std::move(id),std::move(title),std::move(type),{}},std::move(uid)};
}
void history(){
    Directory dir;
    auto first=song(u"asdf",u"sc_ar1",u"soundcloud",u"Uid1");
    auto second=song(u"./File.mp3",u"me_ar2",u"media",u"Uid2");
    auto third=song(u"kitty",u"tw_ar3",u"twitch",u"Uid3");
    {
        NativeDbStore db(dir.fd);assert(db.open(true)==I::ok);
        NativeHistoryStore history(db,"bot1",32);
        auto a=history.log(first,1,false);assert(a.status==I::ok&&a.entry->id==1);
        assert(history.log(first,2,false).entry->play_count==2);
        assert(history.log(second,3,false).entry->id==2);
        auto revision=db.revision();dir.block();
        assert(history.rename(1,u"not committed")==I::io_error&&db.revision()==revision);
        dir.unblock();
        assert(history.snapshot()->find_id(1)->resource.title==u"sc_ar1");
    }
    {
        NativeDbStore db(dir.fd);assert(db.open(false)==I::ok);
        NativeHistoryStore history(db,"bot1",32),other(db,"bot2",32);
        auto state=history.snapshot();assert(state&&state->size()==2&&other.snapshot()->size()==0);
        auto rows=state->search({},[](auto text){return ResourceText(text);});
        assert(rows.size()==2&&rows[0].id==2&&rows[1].play_count==2);
        assert(history.rename(1,u"sc_ar1X")==I::ok);
        first.invoker_uid=u"Uid4";assert(history.log(first,4,false).entry->user_uid==u"Uid1");
        assert(history.rename(2,u"me_ar2_long")==I::ok);
        assert(history.remove(1)==I::ok&&history.log(third,5,false).entry->id==3);
        assert(history.remove(2)==I::ok);
    }
    {
        NativeDbStore db(dir.fd);assert(db.open(false)==I::ok);
        NativeHistoryStore history(db,"bot1",32);auto state=history.snapshot();
        assert(state&&state->size()==1&&state->find_id(3)->resource==third.resource);
        assert(history.log(first,6,true).entry->id==1); // persisted FIFO deletion list
        assert(history.log(second,7,false).entry->id==4); // no reuse unless requested
        assert(history.remove(999)==I::missing);
        NativeHistoryStore invalid(db,"../outside",32);assert(!invalid.snapshot());
    }
}
NativeClientCall message(const RankingClient& actor,std::u16string text){
    NativeClientCall call;call.client_uid=actor.uid;call.client_id=actor.id;
    call.database_id=actor.database_id;call.text_message=std::move(text);return call;
}
void credits(){
    Directory dir;Constants conf;
    RankingClient alice{ClientId{1},ClientDbId{2},ChannelId{3},Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Alice","DE",{},true,{}};
    RankingClient bob{ClientId{4},ClientDbId{5},ChannelId{3},Uid{"BAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Bob","DE",{},true,{}};
    {
        NativeDbStore db(dir.fd);assert(db.open(true)==I::ok);
        NativeUserRepository users(db);
        TSUser a,b;a.Id=std::string(24,'a');a.UserID=alice.uid;a.ClientID=alice.id;a.Name="Alice";a.Score=100;
        b.Id=std::string(24,'b');b.UserID=bob.uid;b.ClientID=bob.id;b.Name="Bob";b.Score=50;
        assert(users.insert(a)==I::ok&&users.insert(b)==I::ok);
        auto stale=*users.revision();
        unsigned replies=0;CreditOutcome last=CreditOutcome::invalid;
        RankingCreditModule module(users,conf,[&](const auto&){return std::optional(alice);},
            [&](const auto&,const auto& result){++replies;last=result.outcome;});
        RankingCommandManager manager([](const auto&,auto){return true;});
        assert(manager.load_module(module));manager.seal();
        bool result=false;
        auto dispatch=[&](ResourceText text){
            result=false;
            assert(manager.try_handle_command(message(alice,std::move(text)),[&](auto ok){result=ok.value_or(false);}));
            return result;
        };
        assert(dispatch(u"sendcredit 25 Bob")&&last==CreditOutcome::committed&&replies==1);
        assert(users.find_one(alice.uid)->Score==75&&users.find_one(bob.uid)->Score==75);
        assert(users.update_atomic(stale,std::span(&a,1))==I::invalid);
        assert(!dispatch(u"sendcredits -1 Bob")&&!dispatch(u"sendcredit 1")&&!dispatch(u"sendcredit 1 Alice"));
        assert(!dispatch(u"addcredit 10")&&last==CreditOutcome::denied);
        dir.block();assert(!dispatch(u"sendcredit 5 Bob")&&last==CreditOutcome::storage_error);dir.unblock();
        assert(users.find_one(alice.uid)->Score==75&&users.find_one(bob.uid)->Score==75);
        alice.groups={conf.admin_group};
        assert(dispatch(u"addusercredit 5 Bob")&&dispatch(u"addcredit 10"));
        auto forged=message(alice,u"sendcredit 1 Bob");forged.client_id=ClientId{99};
        assert(module.execute(forged,"sendcredit",true).outcome==CreditOutcome::denied);
        auto revision=*db.revision();
        const std::array duplicate{NativeDbStore::Mutation{"tsusers",a.Id,NativeJson{NativeJson::Object{}},true},
            NativeDbStore::Mutation{"tsusers",a.Id,NativeJson{NativeJson::Object{}},true}};
        assert(db.commit(revision,duplicate)==I::invalid&&db.revision()==revision);
    }
    {
        NativeDbStore db(dir.fd);assert(db.open(false)==I::ok);NativeUserRepository users(db);
        assert(users.find_one(alice.uid)->Score==85&&users.find_one(bob.uid)->Score==80);
    }
}
}
int main(){history();credits();}
