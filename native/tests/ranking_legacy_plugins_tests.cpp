// Source-only deterministic checks. No external API or TS connection.
#include "mssv/ranking_moderation.h"
#include "mssv/ranking_channel_visits.h"
#include "mssv/native_watch_party.h"
#include <cassert>
using namespace mssv::ranking;
int main() {
    BadUsernameRules rules;
    assert(rules.load("exact\r\n*piece*\n"));
    assert(rules.matches("EXACT")&&rules.matches("aPIECEb")&&!rules.matches("exactly"));
    assert(!rules.load("*")&&rules.matches("exact"));
    MoveRateMonitor monitor;
    const auto now=std::chrono::steady_clock::time_point{};
    const Uid uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="};
    for(int i=0;i<3;++i)assert(monitor.moved(ClientId{1},uid,now)==MoveRate::allowed);
    assert(monitor.moved(ClientId{1},uid,now)==MoveRate::alert);
    assert(monitor.moved(ClientId{1},uid,now+std::chrono::seconds{5})==MoveRate::alert);
    assert(monitor.moved(ClientId{1},uid,now+std::chrono::seconds{6})==MoveRate::allowed);
    monitor.disconnect(ClientId{1});
    ChannelVisits visits;
    assert(visits.load(R"({"2":1})",R"([5])"));
    assert(visits.count(ChannelId{2})==1);
    assert(visits.record(ChannelId{2})&&visits.count(ChannelId{2})==2);
    assert(!visits.load(R"({"2":-1})","[]")&&visits.count(ChannelId{2})==2);
    const std::array channels{
        VisitChannel{ChannelId{1},ChannelId{0},"Parent","",false},
        VisitChannel{ChannelId{2},ChannelId{0},"Visited","",false},
        VisitChannel{ChannelId{3},ChannelId{1},"Child","",false},
        VisitChannel{ChannelId{4},ChannelId{0},"Unused","",false},
        VisitChannel{ChannelId{5},ChannelId{0},"Ignored","",false},
        VisitChannel{ChannelId{6},ChannelId{0},"Occupied","",true}};
    assert(!visits.mark_candidates(channels,ChannelId{1},"01-01-2027",false));
    const auto mark=visits.mark_candidates(channels,ChannelId{1},"01-01-2027",true);
    assert(mark&&mark->size()==1&&mark->front().id==ChannelId{4});
    auto report=visits.report(channels,ChannelId{1},100);
    assert(report&&report->size()>1);
    auto v=visits.save_visits(),i=visits.save_ignored();
    ChannelVisits restored;
    assert(v&&i&&restored.load(*v,*i)&&restored.count(ChannelId{2})==2);
    const auto req=mssv::watch_party_request("a\"b");
    assert(req&&req->body==R"({"video":"a\"b"})");
    assert(mssv::watch_party_response(200,R"({"name":"/room-1"})","")->ends_with("/watch/room-1"));
    assert(!mssv::watch_party_response(200,R"({"name":"/../evil"})",""));
    assert(!mssv::watch_party_response(503,R"({"name":"ok"})",""));
}
