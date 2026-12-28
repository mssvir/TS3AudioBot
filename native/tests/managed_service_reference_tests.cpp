// Licensed under OSL-3.0. Native replacements for managed runtime/web/storage fixture boundaries.
#include "mssv/native_compatibility_probe.h"
#include "mssv/native_web_server.h"
#include "mssv/native_plugins.h"
#include "../../validation/native_build_data.h"
#include <cassert>
#include <cstdlib>
#include <sstream>
using namespace mssv;
namespace {
struct Directory {
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");
        assert(tmp&&tmp[0]=='/');
        path=std::string(tmp)+"/native-runtime-reference-XXXXXX";
        assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        assert(fd>=0);
    }
    ~Directory(){
        for(auto file:{"native-documents.v1.json",".native-documents.v1.json.native-next","unsupported"})
            (void)unlinkat(fd,file,0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
};
void storage(){
    using I=NativeConfigIo;
    Directory dir;
    std::ostringstream missing;
    assert(native_compatibility_probe(dir.fd,"native-documents.v1.json",missing)==3);
    assert(missing.str().find("database_probe=missing")!=std::string::npos);
    assert(faccessat(dir.fd,"native-documents.v1.json",F_OK,0)==-1&&errno==ENOENT);
    {
        NativeDbStore db(dir.fd);
        assert(db.open(true)==I::ok);
        NativeJson row{NativeJson::Object{{"name",NativeJson{std::string("synthetic")}}}};
        assert(db.upsert("fixture","one",row)==I::ok);
        // An abandoned staging file forces an attempted update to fail.
        assert(native_config_io_detail::write_file(dir.fd,".native-documents.v1.json.native-next","interrupted",false)==I::ok);
        NativeJson rejected{NativeJson::Object{{"name",NativeJson{std::string("aborted")}}}};
        assert(db.upsert("fixture","one",rejected)==I::io_error);
        assert(db.find("fixture","one")&&std::get<std::string>(db.find("fixture","one")->member("name")->value)=="synthetic");
        assert(unlinkat(dir.fd,".native-documents.v1.json.native-next",0)==0&&db.checkpoint());
    }
    std::string before,after;
    assert(native_config_io_detail::read_file(dir.fd,"native-documents.v1.json",before)==I::ok);
    std::ostringstream compatible;
    assert(native_compatibility_probe(dir.fd,"native-documents.v1.json",compatible)==0);
    assert(compatible.str().find("database_probe=compatible")!=std::string::npos);
    assert(compatible.str().find("synthetic")==std::string::npos&&compatible.str().find(dir.path)==std::string::npos);
    assert(native_config_io_detail::read_file(dir.fd,"native-documents.v1.json",after)==I::ok&&after==before);
    {NativeDbStore reopened(dir.fd);assert(reopened.open(false)==I::ok);
        auto row=reopened.find("fixture","one");assert(row&&std::get<std::string>(row->member("name")->value)=="synthetic");}
    assert(native_config_io_detail::write_file(dir.fd,"unsupported","not a native document",false)==I::ok);
    std::ostringstream unsupported;
    assert(native_compatibility_probe(dir.fd,"unsupported",unsupported)==3);
    assert(unsupported.str().find("database_probe=incompatible")!=std::string::npos);
    assert(native_config_io_detail::read_file(dir.fd,"unsupported",after)==I::ok&&after=="not a native document");
}
class FixturePlugin final:public NativeCorePlugin {
    unsigned& starts_;unsigned& stops_;
public:
    FixturePlugin(unsigned& starts,unsigned& stops):starts_(starts),stops_(stops){}
    NativePluginResponse initialize()override{++starts_;return NativePluginResponse::ok;}
    void shutdown()noexcept override{++stops_;}
    NativeCommandBag commands()override{
        NativeCommandBag bag;
        bag.commands.push_back({{u"fixture",{},{}},[](auto&,auto){return NativeCommandResult{std::u16string(u"ok"),{}};}});
        return bag;
    }
};
void plugin(){
    unsigned starts=0,stops=0;
    std::unique_ptr<NativeCommandDispatcher> dispatcher;
    NativePluginManager registry([&](std::size_t,std::uint64_t context,const NativeCommandBag& bag){
        assert(context==0&&!dispatcher);
        auto staged=std::make_unique<NativeCommandDispatcher>();
        if(!bag.register_into(*staged))return false;
        staged->seal();dispatcher=std::move(staged);return true;
    },[&](std::size_t,std::uint64_t){dispatcher.reset();return true;});
    assert(registry.add("fixture",{"fixture","","","",""},NativePluginType::core_plugin,
        [&](auto){return std::make_unique<FixturePlugin>(starts,stops);}));
    assert(!registry.add("invalid",{},NativePluginType::none,{}));
    assert(!dispatcher&&registry.start("fixture")==NativePluginResponse::ok&&dispatcher&&starts==1);
    NativeCommandContext context;context.authorize=[](auto right){return right==u"cmd.fixture";};
    auto result=dispatcher->execute(u"!fixture",context);
    assert(result.ok()&&result.text()==u"ok");
    assert(registry.shutdown()&&!dispatcher&&stops==1);
}
void web(){
    using B=NativeWebPlan::Bind;
    const std::array<std::string,2> wildcard{"*","http://127.0.0.1"};
    const std::array<std::string,1> local{"localhost"},explicit_local{"http://127.0.0.1"};
    auto any=native_web_plan(true,false,wildcard,8080),loop=native_web_plan(true,false,local,8080);
    auto explicit_plan=native_web_plan(false,true,explicit_local,8080);
    assert(any&&any->bind==B::any&&any->hosts.size()==1);
    assert(loop&&loop->bind==B::loopback&&explicit_plan&&explicit_plan->bind==B::explicit_hosts);
    assert(explicit_plan->api&&explicit_plan->api_implicit&&explicit_plan->interface);
    assert(!native_web_plan(true,false,explicit_local,0)); // production plan requires explicit nonzero port
    static_assert(NativeWebPlan::max_request_body==3000000);
    using ts::HttpReadStatus;using ts::parse_native_http_read_request;
    assert(parse_native_http_read_request("GET /api/bot/list HTTP/1.1\r\nHost: localhost\r\n\r\n").status==HttpReadStatus::ready);
    assert(parse_native_http_read_request("POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 3000001\r\nExpect: 100-continue\r\n\r\n").status==HttpReadStatus::malformed);
    // Current native API is deliberately header-only, including rejection of small bodies.
    assert(parse_native_http_read_request("POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 1\r\n\r\n").status==HttpReadStatus::malformed);
}
void runtime(){
    static_assert(__cplusplus>=202002L,"native source fixture requires C++20");
    auto data=native_runtime_data();
    assert(data.runtime=="C++20"&&!data.full_name.empty());
    auto validation=mssv::validation::build_data();
    assert(validation.version=="0.0.0-validation"&&validation.branch=="validation"&&
        validation.commit_sha=="validation"&&validation.configuration=="validation");
    NativeBuildData normal;
    assert(normal.version!="0.0.0-validation"&&normal.branch!="validation");
}
}
int main(){storage();plugin();web();runtime();}
