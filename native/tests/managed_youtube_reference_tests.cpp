// Licensed under OSL-3.0. Deterministic YouTube selection cases, no live provider calls.
#include "mssv/native_ytdl.h"
#include <cassert>
#include <array>
using namespace mssv;
namespace {
NativeYtdlFormat format(ResourceText id,ResourceText codec,ResourceText video,ResourceText url,int w=0,int h=0){
    NativeYtdlFormat f{};f.format_id=std::move(id);f.acodec=std::move(codec);
    f.vcodec=std::move(video);f.url=std::move(url);f.width=w;f.height=h;return f;
}
void cases(){
    for(auto url:{u"https://manifest.googlevideo.com/api/manifest/hls_playlist/test",u"https://example.com/video.m3u8",u"https://example.com/hls_playlist/video"})
        assert(native_is_hls_manifest(url));
    for(auto url:{u"https://example.com/video.mp4",u""})assert(!native_is_hls_manifest(url));
    std::array formats{
        format(u"92",u"mp4a.40.5",u"avc1",u"https://example.com/92.m3u8",256,144),
        format(u"93",u"mp4a.40.2",u"avc1",u"https://example.com/93.m3u8",640,360),
        format(u"95",u"mp4a.40.2",u"avc1",u"https://example.com/95.m3u8",1280,720)};
    assert(native_filter_best_enhanced(formats)==&formats[1]); // all bitrates absent
    formats[2].url=u"https://example.com/direct.mp4";
    assert(native_filter_best_enhanced(formats)==&formats[2]);
    auto audio=format(u"audio",u"mp4a.40.2",u"none",u"https://example.com/audio.m4a");
    std::array direct{formats[2],audio};
    assert(native_filter_best_enhanced(direct)==&direct[1]);
    std::array codecs{
        format(u"1",u"mp4a.40.5",u"none",u"https://example.com/he.m4a"),
        format(u"2",u"mp4a.40.2",u"none",u"https://example.com/lc.m4a")};
    assert(native_filter_best_enhanced(codecs)==&codecs[1]);
    assert(native_filter_best_enhanced(codecs,[](const auto& f){return f.format_id==u"1";})==&codecs[0]);
    assert(!native_filter_best_enhanced(codecs,[](const auto&){return false;}));
    assert(native_codec_quality(ResourceText(u"opus"))==native_codec_quality(ResourceText(u"mp4a.40.2")));
    direct[1].acodec=u"none";assert(native_filter_best_enhanced(direct)==&direct[0]);
    direct[0].url.reset();assert(!native_filter_best_enhanced(direct));
}
}
int main(){cases();}
