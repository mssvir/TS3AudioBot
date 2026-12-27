// Licensed under OSL-3.0. Offline private daemon owner-manifest fixtures.
#include "mssv/native_youtube_daemon_owner.h"
#include "mssv/native_youtube_plugin_loader.h"
#include <cassert>

using namespace mssv;
namespace {
const std::string manifest=R"({"version":1,
"helper":{"path":"/opt/mssv-ytdl/mssv_native_ytdl_sandbox","sha256":"0000000000000000000000000000000000000000000000000000000000000000"},
"program":{"path":"/opt/mssv-ytdl/yt-dlp","sha256":"0000000000000000000000000000000000000000000000000000000000000000"},
"python":null,"dependencies":[],"read_paths":["/usr/lib","/etc/ssl/certs","/dev/null"],"executables":[],
"egress_pins":[{"host":"www.youtube.com","ipv4":"93.184.216.34"}],
"media_pins":[{"host":"r1.googlevideo.com","ipv4":"93.184.216.35"},{"host":"i.ytimg.com","ipv4":"93.184.216.36"}]})";

std::string change(std::string_view from,std::string_view to){
    auto text=manifest;const auto where=text.find(from);assert(where!=text.npos);text.replace(where,from.size(),to);return text;
}
}

int main(int argc,char** argv){
    assert(!NativeYoutubePluginHandle::load("{}",manifest));
    assert(!NativeYoutubePluginHandle::load(R"({"path":"/tmp/mssv_native_youtube_plugin.so","sha256":"0000000000000000000000000000000000000000000000000000000000000000"})",manifest));
    // Load only the offline test-build module to inspect its ABI. The real
    // daemon loader separately requires immutable owner-controlled custody.
    assert(argc==2);
    void* module=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);assert(module);
    const auto entry=reinterpret_cast<NativeYoutubePluginEntry>(dlsym(module,native_youtube_plugin_symbol));assert(entry);
    const auto* api=entry();assert(api&&api->abi==native_youtube_plugin_abi&&api->size==sizeof(NativeYoutubePluginApi));
    assert(api->create&&api->destroy&&!api->create("{}",2));
    assert(dlclose(module)==0);
    auto plan=NativeYoutubeOwnerPlan::parse(manifest);
    assert(plan&&plan->sandbox.pins.size()==1&&plan->media.size()==2&&!plan->interpreter);
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":2")));
    auto version2=change("\"version\":1","\"version\":2,\"node_runtime\":null");
    auto v2=NativeYoutubeOwnerPlan::parse(version2);assert(v2&&v2->sandbox.node_runtime.empty());
    auto node=change("\"version\":1","\"version\":2,\"node_runtime\":\"/opt/mssv-ytdl/node\"");
    assert(!NativeYoutubeOwnerPlan::parse(node));
    const auto dep=node.find("\"dependencies\":[]");assert(dep!=node.npos);
    node.replace(dep,std::string_view("\"dependencies\":[]").size(),
        R"("dependencies":[{"path":"/opt/mssv-ytdl/node","sha256":"0000000000000000000000000000000000000000000000000000000000000000"}])");
    assert(!NativeYoutubeOwnerPlan::parse(node));
    const auto exe=node.find("\"executables\":[]");assert(exe!=node.npos);
    node.replace(exe,std::string_view("\"executables\":[]").size(),R"("executables":["/opt/mssv-ytdl/node"])");
    auto runtime=NativeYoutubeOwnerPlan::parse(node);assert(runtime&&runtime->sandbox.node_runtime=="/opt/mssv-ytdl/node");
    assert(!NativeYoutubeDaemonOwner::load(node)); // artificial pins, no install or launch
    auto v3=change("\"version\":1","\"version\":3,\"node_runtime\":null,\"cookie_file\":\"/var/lib/mssv-ytdl/fixture.txt\"");
    auto credentials=NativeYoutubeOwnerPlan::parse(v3);
    assert(credentials&&credentials->sandbox.node_runtime.empty()&&credentials->sandbox.cookie_file=="/var/lib/mssv-ytdl/fixture.txt");
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":3,\"node_runtime\":null,\"cookie_file\":\"/home/user/cookies.txt\"")));
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":3,\"node_runtime\":null,\"cookie_file\":\"/var/lib/mssv-ytdl/../cookies.txt\"")));
    assert(!NativeYoutubeDaemonOwner::load(v3)); // no real credentials or pinned artifacts used
    auto v4=change("\"version\":1","\"version\":4,\"node_runtime\":null,\"cookie_file\":null,\"upstream_proxy_port\":10809");
    auto routed=NativeYoutubeOwnerPlan::parse(v4);assert(routed&&routed->sandbox.upstream_proxy_port==10809);
    for(auto invalid:{"0","65536","-1","\"10809\"","{\"host\":\"127.0.0.1\",\"port\":10809}"}){
        auto candidate=v4;const auto where=candidate.find("10809");assert(where!=candidate.npos);
        candidate.replace(where,5,invalid);assert(!NativeYoutubeOwnerPlan::parse(candidate));
    }
    auto direct=change("\"version\":1","\"version\":4,\"node_runtime\":null,\"cookie_file\":null,\"upstream_proxy_port\":null");
    auto direct_plan=NativeYoutubeOwnerPlan::parse(direct);assert(direct_plan&&direct_plan->sandbox.upstream_proxy_port==0);
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":1,\"version\":1")));
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":1,\"cookies\":\"secret\"")));
    assert(!NativeYoutubeOwnerPlan::parse(change("93.184.216.34","127.0.0.1")));
    assert(!NativeYoutubeOwnerPlan::parse(change("www.youtube.com","www.youtube.com.evil.example")));
    assert(!NativeYoutubeOwnerPlan::parse(change("r1.googlevideo.com","fake.example")));
    assert(!NativeYoutubeOwnerPlan::parse(change("/usr/lib","/home/user")));
    assert(!NativeYoutubeOwnerPlan::parse(change("/opt/mssv-ytdl/yt-dlp","/opt/mssv-ytdl/../fake")));
    assert(!NativeYoutubeDaemonOwner::load(manifest)); // artificial pins, no installation or process launch
    auto assets=NativeYoutubeHttp::admit(plan->media);assert(assets);
    assert(assets->admitted_uri(u"https://r1.googlevideo.com/videoplayback?sig=fixture"));
    assert(assets->admitted_uri(u"https://i.ytimg.com/vi/abcdefghijk/mqdefault.jpg"));
    assert(!assets->admitted_uri(u"https://r2.googlevideo.com/videoplayback?sig=fixture")&&
        !assets->admitted_uri(u"https://r1.googlevideo.com/another_path?sig=fixture"));
}
