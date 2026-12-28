// Source-only deterministic tests; no live service, file or HTTP access.
#include "mssv/ranking_auto_channel.h"
#include "mssv/ranking_channel_activity.h"
#include "mssv/native_plugin_chat.h"
#include <cassert>
using namespace mssv::ranking;
int main() {
    std::vector<AutoChannelRow> rows{
        {ChannelId{1},ChannelId{},"Root",0,0,true},
        {ChannelId{2},ChannelId{1},"▪ ■ ┐ (2) Player-Channels ▪ ↓",0,0,true},
        {ChannelId{3},ChannelId{2},"│→ (2) Players-ALPHA",2,1,true},
        {ChannelId{4},ChannelId{2},"│→ (2) Players-BRAVO",2,0,true},
        {ChannelId{5},ChannelId{2},"│→ (2) Players-CHARLIE",2,0,true},
        {ChannelId{6},ChannelId{2},"│→ (2) Players-DELTA",2,0,true}};
    std::set<ChannelId> owned{ChannelId{2},ChannelId{3},ChannelId{4},ChannelId{5},ChannelId{6}};
    auto p=AutoChannelPolicy::plan(ChannelId{1},rows,owned,false);
    assert(p&&p->size()==1&&p->front().kind==AutoChannelKind::remove_empty&&p->front().target==ChannelId{6});
    owned.erase(ChannelId{2});
    assert(!AutoChannelPolicy::plan(ChannelId{1},rows,owned,false));
    owned.insert(ChannelId{2});
    rows.resize(4);
    p=AutoChannelPolicy::plan(ChannelId{1},rows,owned,false);
    assert(p&&p->size()==1&&p->front().kind==AutoChannelKind::create_child);
    assert(p->front().name!="│→ (2) Players-BRAVO");
    assert(user_channel_spec(ChannelId{1},"Room"));
    assert(!user_channel_spec(ChannelId{1},"bad\nname"));
    RankingClient a{ClientId{1},ClientDbId{1},ChannelId{2},
        Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Alice","DE",{},true,{}};
    RankingClient b{ClientId{2},ClientDbId{2},ChannelId{2},
        Uid{"BAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Bob","US",{},true,{}};
    std::array clients{a,b};
    ChannelActivity activity;
    auto now=std::chrono::steady_clock::time_point{};
    assert(activity.observe(clients,now));
    assert(activity.observe(clients,now+std::chrono::seconds{5}));
    assert(activity.totals().at(ChannelId{2})==10000);
    clients[1].channel=ChannelId{3};
    assert(activity.observe(clients,now+std::chrono::seconds{10}));
    assert(activity.totals().at(ChannelId{2})==15000);
    assert(activity.observe(clients,now+std::chrono::seconds{30}));
    assert(activity.totals().at(ChannelId{2})==15000);
    activity.disconnect();
    assert(activity.observe(clients,now+std::chrono::seconds{31}));
    assert(activity.totals().at(ChannelId{2})==15000);
    assert(control_move(clients,ClientId{1},ClientId{2},ChannelId{3},ChannelId{2},ChannelId{1})==ControlMove::to_home);
    auto request=mssv::plugin_chat_request("hello");
    assert(request&&request->url=="https://api.openai.com/v1/chat/completions");
    assert(mssv::NativeJsonParser::parse(request->body));
    assert(!mssv::plugin_chat_request("hello","bad/model"));
    auto response=mssv::plugin_chat_response(200,R"({"choices":[{"message":{"content":"[url]hi[/url]"}}]})");
    assert(response&&response->find("[url]")==std::string::npos);
    assert(!mssv::plugin_chat_response(401,"{}"));
}
