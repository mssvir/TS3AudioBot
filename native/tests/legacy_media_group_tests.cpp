// Deterministic source checks only.
#include "mssv/native_legacy_media_plugins.h"
#include "mssv/ranking_group_requests.h"
#include <cassert>
using namespace mssv;
int main() {
    assert(legacy_youtube_id(u"[url]https://youtu.be/abcdefghijk[/url]")==u"abcdefghijk");
    assert(!legacy_youtube_id(u"https://youtube.com.evil/watch?v=abcdefghijk"));
    assert(legacy_youtube_duration("P1DT2H3M4S")=="02;03;04");
    assert(!legacy_youtube_duration("PT2M1H"));
    assert(!legacy_youtube_duration("PT"));
    auto title=legacy_youtube_title(200,R"({"items":[{"id":"abcdefghijk","snippet":{"title":"[b]test"},"contentDetails":{"duration":"PT4M"}}]})",u"abcdefghijk");
    assert(title&&title->find("［b］test")!=std::string::npos);
    LegacyYoutubeCounter counter;
    assert(counter.record(1)&&counter.record(1)&&counter.count()==2);
    assert(counter.record(2)&&counter.count()==1&&!counter.record(1));
    LegacyMp3Catalog catalog;
    std::vector<std::string> names{"B.mp3","A.MP3"};
    assert(catalog.replace(names)&&catalog.find("A")=="A.MP3");
    assert(!catalog.find("*")&&!catalog.random_at(2));
    names.push_back("../escape.mp3");
    assert(!catalog.replace(names)&&catalog.size()==2);
    assert(legacy_now_playing("mp3/A.MP3","ignored",3)=="Now playing: A.MP3");
    using namespace mssv::ranking;
    NativeTsClientView view;
    assert(view.begin(1,1));
    const std::string uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    std::vector<NativeBotClientEntry> clients{{1,2,3,uid,"Alice"}};
    assert(view.refresh(1,clients));
    TSUser user;
    user.ClientID=ts::catalog::ClientId{1};user.UserID=ts::catalog::Uid{uid};
    auto target=group_target(view,1,user);
    assert(target&&ranking_group_list(view,*target));
    std::array allowed{ts::catalog::ServerGroupId{7}};
    assert(ranking_group_mutation(view,*target,allowed[0],true,true,allowed));
    assert(!ranking_group_mutation(view,*target,allowed[0],true,false,allowed));
    view.invalidate(1);
    assert(!ranking_group_list(view,*target));
}
