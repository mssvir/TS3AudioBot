// Licensed under OSL-3.0. Offline typed backend and quiet process fixtures.
#include "mssv/native_ytdl_capture.h"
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
    auto direct=adapter.backend();
    assert(direct.metadata(context,u"--exec").error==NativeResolveError::invalid);
    reply.json=R"({"id":"otherid0000","extractor":"youtube","formats":[]})";
    assert(direct.metadata(context,video).error==NativeResolveError::provider_error);
    reply.json=R"({"id":"abcdefghijk","extractor":"youtube","formats":[{"abr":-1}]})";
    assert(direct.metadata(context,video).error==NativeResolveError::provider_error);
    reply.json=R"({"entries":[{"id":"abcdefghijk","title":"One","ie_key":"Youtube"},null,{"id":"12345678901","ie_key":"Other"}]})";
    auto search=resolver.search(context,u"youtube",u"--exec literal");
    assert(search.ok()&&search.value->size()==1&&targets.back()=="ytsearch10:--exec literal");
    auto playlist=resolver.load_playlist(context,u"https://www.youtube.com/watch?v=abcdefghijk&list=PLabc");
    assert(playlist.ok()&&targets.back()=="https://www.youtube.com/playlist?list=PLabc");
    auto size=targets.size();
    assert(!direct.search(context,u"bad\nquery").ok()&&targets.size()==size);
    reply={S::overflow};
    assert(direct.search(context,u"song").error==NativeResolveError::rejected);
    reply={S::failed};
    assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==NativeResolveError::provider_error);
    reply={S::cleanup_failed};
    assert(direct.search(context,u"song").error==NativeResolveError::internal_error);
    assert(resolver.load(context,NativeAudioResource{video,{},u"youtube",{}}).error==NativeResolveError::internal_error);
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
    assert(argc==1);backend();capture(argv[0]);
}
