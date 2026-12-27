// Licensed under OSL-3.0. Offline typed backend and quiet process fixtures.
#include "mssv/native_ytdl_capture.h"
#include "mssv/native_resolver_jobs.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <thread>
using namespace mssv;
using namespace std::chrono_literals;
namespace {
constexpr auto video=u"abcdefghijk";
constexpr auto json=R"({"id":"abcdefghijk","extractor":"youtube","title":"Track","duration":12.5,"formats":[{"vcodec":"avc1","acodec":"opus","url":"https://audio.example/video","abr":256},{"vcodec":"none","acodec":"opus","url":"https://audio.example/audio?sig=private","abr":128},{"vcodec":"none","acodec":"none","url":"https://audio.example/none"},{"vcodec":"none","acodec":"opus","url":"file:///etc/passwd"}]})";
void backend(){
    using S=NativeYtdlStatus;
    std::stop_source stop;
    NativeResolveContext context{stop.get_token(),std::chrono::steady_clock::now()+3s,
        [](auto url){return url.starts_with(u"https://www.youtube.com/")||url.starts_with(u"https://audio.example/");}};
    std::vector<std::string> targets;
    NativeYtdlCapture reply{S::ok,json};
    NativeYtdlMetadataBackend adapter("/trusted/yt-dlp",[&](const auto& invocation,auto token,auto){
        assert(invocation.executable=="/trusted/yt-dlp"&&!token.stop_requested());
        const auto& args=invocation.arguments;
        assert(args[args.size()-2]=="--"&&std::ranges::find(args,"--ignore-config")!=args.end());
        assert(std::ranges::find(args,"--simulate")!=args.end()&&std::ranges::find(args,"--cookies")==args.end());
        assert(ytdl_backend_detail::valid_metadata_invocation(invocation));
        assert(std::ranges::find(args,"--no-js-runtimes")!=args.end()&&std::ranges::find(args,"--no-remote-components")!=args.end());
        targets.push_back(args.back());return reply;
    });
    NativeResourceResolver resolver;
    assert(adapter.register_with(resolver)&&!adapter.register_with(resolver));resolver.seal();
    auto result=resolver.load(context,u"https://youtu.be/abcdefghijk");
    // Match canonicalization is tested through explicit typed ID because
    // this fixture's outer admission deliberately denies shortened hosts.
    assert(!result.ok()&&targets.empty());
    result=resolver.load(context,NativeAudioResource{video,{},u"youtube",{}});
    assert(result.ok()&&result.value->play_uri==u"https://audio.example/audio?sig=private");
    assert(result.value->song_info&&result.value->song_info->length==ResourceTicks{125000000});
    assert(targets.back()=="https://www.youtube.com/watch?v=abcdefghijk");
    reply.json=R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"vcodec":"none","acodec":"opus","url":"https://denied.example/high","abr":320},{"vcodec":"none","acodec":"opus","url":"https://audio.example/audio?sig=private","abr":128}]})";
    result=resolver.load(context,NativeAudioResource{video,{},u"youtube",{}});
    assert(result.ok()&&result.value->play_uri==u"https://audio.example/audio?sig=private");
    reply.json=R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"vcodec":"none","acodec":"opus","url":"https://denied.example/high","abr":320}]})";
    assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==NativeResolveError::rejected);
    auto direct=adapter.backend();
    assert(direct.metadata(context,u"--exec").error==NativeResolveError::invalid);
    reply.json=R"({"id":"otherid0000","extractor":"youtube","formats":[]})";
    assert(direct.metadata(context,video).error==NativeResolveError::provider_error);
    reply.json=R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"abr":-1}]})";
    assert(direct.metadata(context,video).error==NativeResolveError::provider_error);
    reply.json=R"({"_type":"playlist","extractor":"youtube:search","extractor_key":"YoutubeSearch","entries":[{"id":"abcdefghijk","title":"One","ie_key":"Youtube"},null,{"id":"12345678901","ie_key":"Other"}]})";
    auto search=resolver.search(context,u"youtube",u"--exec literal");
    assert(search.ok()&&search.value->size()==1&&targets.back()=="ytsearch10:--exec literal");
    assert(!resolver.load_playlist(context,u"https://www.youtube.com/watch?v=abcdefghijk&list=PLabc").ok());
    reply.json=R"({"_type":"playlist","id":"PLabc","extractor":"youtube:tab","extractor_key":"YoutubeTab","entries":[{"id":"abcdefghijk","title":"One","ie_key":"Youtube"}]})";
    auto playlist=resolver.load_playlist(context,u"https://www.youtube.com/watch?v=abcdefghijk&list=PLabc");
    assert(playlist.ok()&&targets.back()=="https://www.youtube.com/playlist?list=PLabc");
    assert(!resolver.load_playlist(context,u"https://www.youtube.com/playlist?list=PLdifferent").ok());
    assert(!resolver.search(context,u"youtube",u"song").ok());
    auto size=targets.size();
    assert(!direct.search(context,u"bad\nquery").ok()&&targets.size()==size);
    reply={S::overflow};
    assert(direct.search(context,u"song").error==NativeResolveError::rejected);
    reply={S::failed};
    assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==NativeResolveError::provider_error);
    for(const auto& [status,expected]:std::array<std::pair<S,NativeResolveError>,5>{{
        {S::provider_timeout,NativeResolveError::provider_timeout},{S::not_found,NativeResolveError::not_found},
        {S::authentication_required,NativeResolveError::authentication_required},{S::no_playable_format,NativeResolveError::no_playable_format},
        {S::network_error,NativeResolveError::network_error}}}){
        reply={status};
        assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==expected);
        assert(direct.search(context,u"song").error==expected);
    }
    reply={S::cleanup_failed};
    assert(direct.search(context,u"song").error==NativeResolveError::cleanup_failed);
    assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==NativeResolveError::cleanup_failed);
    stop.request_stop();size=targets.size();
    assert(direct.search(context,u"song").error==NativeResolveError::cancelled&&targets.size()==size);
}
void capture(const std::string& executable){
    using S=NativeYtdlStatus;
    NativeYtdlProcessCapture denied({});
    NativeYtdlInvocation invocation{executable,{"--fixture","ok"}};
    assert(denied(invocation,{},std::chrono::steady_clock::now()+3s).status==S::denied);
    NativeYtdlProcessCapture runner([&](const auto& v){
        return v.executable==executable&&v.arguments.size()==2&&v.arguments[0]=="--fixture";
    });
    const auto deadline=[](){return std::chrono::steady_clock::now()+3s;};
    const auto before=mssv_session_active_count();
    auto result=runner(invocation,{},deadline());
    assert(result.status==S::ok&&result.json=="fixture"&&mssv_session_active_count()==before);
    // Deliberately non-CLOEXEC parent fd and environment value. Neither may
    // reach the child; the inherited fd must remain valid in the parent.
    audio::FfmpegDescriptor leak(open("/dev/null",O_RDONLY));
    assert(leak&&leak.get()>2&&setenv("MSSV_YTDL_FIXTURE_SECRET","fixture-secret",1)==0);
    assert((fcntl(leak.get(),F_GETFD)&FD_CLOEXEC)==0);
    invocation.arguments[1]="restricted:"+std::to_string(leak.get());
    result=runner(invocation,{},deadline());
    assert(unsetenv("MSSV_YTDL_FIXTURE_SECRET")==0&&fcntl(leak.get(),F_GETFD)>=0);
    assert(result.status==S::ok&&result.json=="restricted"&&mssv_session_active_count()==before);
    invocation.arguments[1]="fail";
    assert(runner(invocation,{},deadline()).status==S::failed&&mssv_session_active_count()==before);
    invocation.arguments[1]="overflow";
    assert(runner(invocation,{},deadline()).status==S::overflow&&mssv_session_active_count()==before);
    invocation.arguments[1]="sleep";
    assert(runner(invocation,{},std::chrono::steady_clock::now()+150ms).status==S::timeout&&mssv_session_active_count()==before);
    std::stop_source stop;stop.request_stop();
    assert(runner(invocation,stop.get_token(),deadline()).status==S::cancelled&&mssv_session_active_count()==before);
}

void shared_worker(){
    using Jobs=NativeResolverJobs<1,4>;
    using S=NativeYtdlStatus;
    std::atomic_bool enter_cleanup=false,entered=false;
    auto registry=std::make_shared<NativeResourceResolver>();
    const auto owner=std::this_thread::get_id();
    NativeYtdlMetadataBackend adapter("/trusted/yt-dlp",[&](const auto& invocation,auto stop,auto deadline){
        assert(std::this_thread::get_id()!=owner);
        if(enter_cleanup){
            entered=true;
            while(!stop.stop_requested()&&Jobs::Clock::now()<deadline)std::this_thread::sleep_for(1ms);
            return NativeYtdlCapture{S::cleanup_failed};
        }
        if(invocation.arguments.back().starts_with("ytsearch10:"))return NativeYtdlCapture{S::ok,
            R"({"_type":"playlist","extractor":"youtube:search","extractor_key":"YoutubeSearch","entries":[{"id":"abcdefghijk","title":"Track","ie_key":"Youtube"}]})"};
        return NativeYtdlCapture{S::ok,json};
    });
    assert(adapter.register_with(*registry));registry->seal();
    Jobs jobs(registry,[](void*,NativePlayResource&&)noexcept{assert(false);return false;});
    const auto take=[&](){
        const auto until=Jobs::Clock::now()+3s;
        while(Jobs::Clock::now()<until){
            assert(jobs.drain_wake());
            if(auto result=jobs.take())return std::move(*result);
            pollfd fd{jobs.fd(),POLLIN,0};(void)poll(&fd,1,20);
        }
        std::abort();
    };
    const auto request=[](){
        Jobs::Request req;req.route=5;req.type=u"youtube";req.deadline=Jobs::Clock::now()+3s;
        req.admit=[](auto url){return url.starts_with(u"https://www.youtube.com/")||url.starts_with(u"https://audio.example/");};
        return req;
    };
    auto query=request();query.kind=Jobs::Kind::search;query.link=u"literal query";
    const auto search=jobs.submit(query);assert(search);
    auto result=take();assert(result.ok()&&result.token==*search&&result.route==5&&result.search&&
        result.search->size()==1&&result.search->front().resource_id==video&&!result.play&&!result.playlist);
    query.type.reset();assert(!jobs.submit(query));
    auto meta=request();meta.kind=Jobs::Kind::by_id;meta.resource={video,{},u"youtube",{}};meta.metadata_only=true;
    assert(jobs.submit(meta));result=take();
    assert(result.ok()&&result.play&&result.play->play_uri.empty()&&result.play->resource.resource_id==video&&result.play->song_info);
    meta.metadata_only=false;assert(jobs.submit(meta));result=take();
    assert(result.ok()&&result.play&&result.play->play_uri==u"https://audio.example/audio?sig=private");
    // A cancelled worker whose process cleanup is unconfirmed must preserve
    // that diagnostic, quarantine new admissions, and publish no URI.
    enter_cleanup=true;query=request();query.kind=Jobs::Kind::search;query.link=u"other query";
    auto token=jobs.submit(query);assert(token);
    const auto until=Jobs::Clock::now()+2s;
    while(!entered&&Jobs::Clock::now()<until)std::this_thread::sleep_for(1ms);
    assert(entered&&jobs.cancel(*token,5));result=take();
    assert(result.cleanup_failed&&result.error==NativeResolveError::cleanup_failed&&!result.ok()&&!result.search&&
        jobs.cleanup_failed()&&!jobs.submit(request()));
    jobs.shutdown();
}
}
int main(int argc,char** argv){
    if(argc==3&&std::string_view(argv[1])=="--fixture"){
        const std::string_view mode=argv[2];
        if(mode=="ok"){std::cout<<"fixture";return 0;}
        if(mode.starts_with("restricted:")){
            int fd=-1;auto value=mode.substr(11);
            auto parsed=std::from_chars(value.data(),value.data()+value.size(),fd);
            char cwd[32]{};char byte=0;
            if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||fd<3||
                std::getenv("MSSV_YTDL_FIXTURE_SECRET")||std::getenv("LD_PRELOAD")||
                std::getenv("PYTHONPATH")||std::getenv("HTTP_PROXY")||
                !getcwd(cwd,sizeof cwd)||std::string_view(cwd)!="/"||read(STDIN_FILENO,&byte,1)!=0)return 9;
            if(fcntl(fd,F_GETFD)>=0||errno!=EBADF)return 10;
            std::cout<<"restricted";return 0;
        }
        if(mode=="fail")return 7;
        if(mode=="overflow"){
            std::string block(8192,'x');
            for(std::size_t i=0;i<=native_ytdl_output_limit/block.size();++i)std::cout<<block;
            return 0;
        }
        if(mode=="sleep"){std::this_thread::sleep_for(2s);return 0;}
        return 2;
    }
    assert(argc==1);backend();shared_worker();capture(argv[0]);
}
