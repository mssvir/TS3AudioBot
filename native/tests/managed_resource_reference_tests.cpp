// Licensed under OSL-3.0. Native parser/provider/history fixture translations.
#include "mssv/native_m3u_reader.h"
#include "mssv/native_youtube_provider.h"
#include "mssv/native_history.h"
#include <cassert>
using namespace mssv;
void m3u_cases(){
    auto parse=[](std::string_view input){
        NativeM3uReader r([](std::string_view){return true;});
        for(char c:input)assert(r.feed(std::string_view(&c,1)));
        assert(!r.entries()&&r.finish());
        return *r.entries();
    };
    auto a=parse(R"M3U(#EXTINF:197,Delain - Delain - We Are The Others
/opt/music/bad/Delain.mp3
#EXTINF:314,MONO - MONO - The Hand That Holds the Truth
/opt/music/bad/MONO.mp3
#EXTINF:223,Deathstars - Deathstars - Opium
/opt/music/bad/Opium.mp3)M3U");
    assert(a.size()==3);
    assert(a[0].title=="Delain - Delain - We Are The Others"&&a[0].track_url=="/opt/music/bad/Delain.mp3");
    assert(a[1].title=="MONO - MONO - The Hand That Holds the Truth"&&a[1].track_url=="/opt/music/bad/MONO.mp3");
    assert(a[2].title=="Deathstars - Deathstars - Opium"&&a[2].track_url=="/opt/music/bad/Opium.mp3");
    auto b=parse(R"M3U(#EXTM3U
#EXTINF:1337,Never gonna give you up
C:\Windows\System32\firewall32.cpl
#EXTINF:1337,Never gonna let you down
C:\Windows\System32\firewall64.cpl)M3U");
    assert(b.size()==2&&b[0].title=="Never gonna give you up"&&b[1].title=="Never gonna let you down");
    assert(b[0].track_url==R"(C:\Windows\System32\firewall32.cpl)"&&b[1].track_url==R"(C:\Windows\System32\firewall64.cpl)");
    auto c=parse(R"M3U(C:\Windows\System32\firewall32.cpl", result[0].TrackUrl);
			Assert.AreEqual(@"C:\Windows\System32\firewall64.cpl", result[1].TrackUrl);
		}

		[Test]
		public void ListWithoutMetaTagsTest()
		{
			var result = M3uReader.TryGetData(new MemoryStream(Encoding.UTF8.GetBytes(
@"
C:\PepeHands.jpg
./do/I/look/like/I/know/what/a/Jaypeg/is
)M3U");
    assert(c.size()==2&&!c[0].title&&!c[1].title);
    assert(c[0].track_url==R"(C:\PepeHands.jpg)"&&c[1].track_url=="./do/I/look/like/I/know/what/a/Jaypeg/is");
}
void provider_cases(){
    NativeYoutubeProvider provider(NativeYoutubeBackend{});
    auto r=provider.resolver();
    NativeResolveContext c{{},std::chrono::steady_clock::time_point::max(),[](auto){return true;}};
    assert(r.resolver_for==u"youtube");
    assert(r.match_resource(c,u"https://www.youtube.com/watch?v=robqdGEhQWo")==NativeMatchCertainty::always);
    assert(r.match_resource(c,u"https://youtu.be/robqdGEhQWo")==NativeMatchCertainty::always);
    assert(r.match_resource(c,u"https://discarded-ideas.org/sites/discarded-ideas.org/files/music/darkforestkeep_symphonic.mp3")==NativeMatchCertainty::never);
    assert(r.match_resource(c,u"http://splamy.de/youtube.com/youtu.be/fake.mp3")!=NativeMatchCertainty::always);
    auto restored=r.restore_link(c,{u"robqdGEhQWo",{},u"youtube",{}});
    assert(restored.ok()&&*restored.value==u"https://youtu.be/robqdGEhQWo");
    assert(r.resource&&r.by_id&&r.playlist&&r.search&&r.thumbnail&&r.restore_link);
    // Old config has no cookies, extractor args or JS runtime.
    NativeYtdlSettings settings{"/usr/bin/yt-dlp",{},{},{}};
    auto invocation=native_ytdl_invocation(settings,NativeYtdlOperation::single,"https://youtu.be/robqdGEhQWo");
    assert(invocation&&invocation->arguments.back()=="https://youtu.be/robqdGEhQWo");
    for(auto option:{"--cookies","--extractor-args","--js-runtime"})
        assert(std::find(invocation->arguments.begin(),invocation->arguments.end(),option)==invocation->arguments.end());
    std::array<NativeYtdlFormat,3> formats{};
    formats[0].acodec=u"mp4a.40.2";formats[0].vcodec=u"avc1.64001F";formats[0].abr=128;formats[0].format_id=u"18";formats[0].url=u"https://example.com/video.mp4";
    formats[1].acodec=u"mp4a.40.2";formats[1].vcodec=u"none";formats[1].abr=128;formats[1].format_id=u"140";formats[1].url=u"https://example.com/audio.m4a";
    formats[2].acodec=u"opus";formats[2].vcodec=u"none";formats[2].abr=160;formats[2].format_id=u"251";formats[2].url=u"https://example.com/audio.webm";
    assert(native_filter_best(formats)==&formats[2]&&native_filter_best_enhanced(formats)==&formats[2]);
    assert(native_filter_best_enhanced(std::span(formats).subspan(1,1))==&formats[1]);
}
void history_cases(){
    // Managed HistoryFileIntegrityTest is commented out. Exercise its
    // intended ordering, reload and deletion at the native snapshot boundary,
    // not claim durable DB or LiteDB integration.
    NativeHistoryState state(16);
    NativeAudioResource a{u"asdf",ResourceText(u"sc_ar1"),u"soundcloud",{}},
        b{u"./File.mp3",ResourceText(u"me_ar2"),u"media",{}},
        c{u"kitty",ResourceText(u"tw_ar3"),u"twitch",{}};
    auto x=state.log({a,ResourceText(u"Uid1")},1,u"anonymous",false);assert(x&&x->id==1);
    auto y=state.log({b,ResourceText(u"Uid2")},2,u"anonymous",false);assert(y&&y->id==2);
    NativeHistoryState restored(16);assert(restored.restore(state.snapshot()));
    auto z=restored.log({c,ResourceText(u"Uid1")},3,u"anonymous",false);assert(z&&z->id==3);
    auto same=restored.log({a,ResourceText(u"Uid2")},4,u"anonymous",false);
    assert(same&&same->id==1&&same->play_count==2&&same->user_uid==u"Uid1");
    auto lower=[](std::u16string_view s){ResourceText out(s);for(auto& ch:out)if(ch>=u'A'&&ch<=u'Z')ch+=32;return out;};
    auto rows=restored.search({},lower);
    assert(rows.size()==3&&rows[0].resource==a&&rows[1].resource==c&&rows[2].resource==b);
    assert(restored.remove(1)&&restored.remove(2)&&!restored.remove(2));
    NativeHistoryState again(16);assert(again.restore(restored.snapshot()));
    assert(again.size()==1&&again.find_resource(c)&&!again.find_resource(a));
}
int main(){m3u_cases();provider_cases();history_cases();}
