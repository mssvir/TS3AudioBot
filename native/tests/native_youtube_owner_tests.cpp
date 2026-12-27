// Licensed under OSL-3.0. Offline private daemon owner-manifest fixtures.
#include "mssv/native_youtube_daemon_owner.h"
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

int main(){
    auto plan=NativeYoutubeOwnerPlan::parse(manifest);
    assert(plan&&plan->sandbox.pins.size()==1&&plan->media.size()==2&&!plan->interpreter);
    assert(!NativeYoutubeOwnerPlan::parse(change("\"version\":1","\"version\":2")));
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
