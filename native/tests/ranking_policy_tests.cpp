// Source-only deterministic checks; no network or filesystem operations.
#include "mssv/ranking_online_counter.h"
#include <cassert>
using namespace mssv::ranking;
int main() {
    Constants conf;
    RankingClient a{ClientId{1},ClientDbId{1},ChannelId{2},
        Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Alice","DE",{ServerGroupId{7}},true,
        std::chrono::minutes{25}};
    RankingClient b{ClientId{2},ClientDbId{2},ChannelId{2},
        Uid{"BAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Bob","US",{ServerGroupId{7}},true,
        std::chrono::minutes{30}};
    std::array rows{a,b};
    assert(channel_user_count(rows,ChannelId{2},conf)==2);
    assert(alone_return_channel("/68",true,ChannelId{2})==ChannelId{68});
    assert(!alone_return_channel("/6/8",true,ChannelId{2}));
    assert(rounded_idle_minutes(std::chrono::seconds{30})==0);
    assert(rounded_idle_minutes(std::chrono::seconds{90})==2);
    conf.send_afk_notice=true;
    AfkPolicy afk;
    auto plan=afk.plan(rows,conf,1);
    assert(plan&&plan->size()==2&&(*plan)[0].kind==AfkActionKind::warn);
    assert(afk.confirm_warning((*plan)[0]));
    assert(afk.plan(rows,conf,1)->size()==1);
    assert(!afk.plan(rows,conf,0));
    assert(afk.plan(rows,conf,2)->size()==2);
    assert(rank_group(0,conf)==ServerGroupId{23});
    assert(rank_group(30*ticks_per_minute,conf)==ServerGroupId{24});
    assert(user_level(0)==0);
    assert(format_online_time(61*10000000LL)=="1 minute 1 second");
    TSUser user;
    user.UserID=a.uid;
    user.LastUpdate=10*ticks_per_minute;
    auto updated=accrue_online_time(user,a,2,12*ticks_per_minute,conf);
    assert(updated&&updated->OnlineTime==2*ticks_per_minute);
    assert(accrue_online_time(user,a,1,12*ticks_per_minute,conf)->OnlineTime==0);
    assert(accrue_online_time(user,a,2,14*ticks_per_minute,conf)->OnlineTime==0);
    OnlineCounter counter;
    auto next=counter.observe(rows,conf,true);
    assert(next&&next->today()==2&&next->current()==2);
    auto saved=next->save();
    assert(saved&&counter.load(*saved)&&counter.today()==2);
    assert(!counter.load(R"({"UserIds":["bad"],"UserNames":[]})"));
    assert(counter.today()==2);
    assert(counter.observe(std::span<const RankingClient>{rows.data(),1},conf,false)->today()==2);
    assert(counter.observe(std::span<const RankingClient>{rows.data(),1},conf,true,true)->today()==1);
    assert(counter_reset_due(2,1,std::chrono::minutes{360},conf));
    assert(!counter_reset_due(2,1,std::chrono::minutes{362},conf));
    CounterStatistics stats;
    assert(!stats.should_sample(false)&&!stats.should_sample(true)&&stats.should_sample(false));
    auto record=CounterStatistics::append("","2026-01-01T00:00:00Z",2);
    assert(record&&CounterStatistics::append(*record,"2026-01-01T00:05:00Z",3));
    assert(!CounterStatistics::append("invalid","2026-01-01T00:00:00Z",2));
}
