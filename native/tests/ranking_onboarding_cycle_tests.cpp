// Deterministic source checks, not executed in the migration phase.
#include "mssv/ranking_onboarding.h"
#include "mssv/ranking_legacy_cycle.h"
#include <cassert>
using namespace mssv::ranking;
int main() {
    Constants conf;
    RankingClient client{ClientId{1},ClientDbId{2},ChannelId{3},
        Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Alice","DE",{ServerGroupId{90}},true,{}};
    TSUser user;
    user.UserID=client.uid;user.ClientID=client.id;user.Score=100;
    auto step=onboarding_step(user,client,"hello","yes","no",1,conf);
    assert(step&&step->changed&&step->next.SetupStep==1);
    step=onboarding_step(step->next,client,"DE","yes","no",2,conf);
    assert(step&&step->next.CountryCode=="de"&&step->next.SetupStep==2);
    step=onboarding_step(step->next,client,"no","yes","no",3,conf);
    assert(step&&!step->next.AcceptedRules&&step->next.SetupStep==2&&!step->grant_member);
    step=onboarding_step(step->next,client,"YES","yes","no",4,conf);
    assert(step&&step->next.AcceptedRules&&step->next.SetupStep==3);
    step=onboarding_step(step->next,client,"yes","yes","no",5,conf);
    assert(step&&step->next.RankingEnabled&&step->next.SetupStep==4);
    step=onboarding_step(step->next,client,"yes","yes","no",6,conf);
    assert(step&&step->next.SetupDone&&step->grant_member&&!step->propose_channel);
    auto restart=onboarding_profile_change(step->next,client,ProfileCommand::restart,"",7);
    assert(restart&&!restart->SetupDone&&!restart->AcceptedRules&&restart->SetupStep==0);
    TSUser other;other.UserID=Uid{"BAAAAAAAAAAAAAAAAAAAAAAAAAA="};other.Score=50;
    auto transfer=stage_credit_transfer(user,client,other,25);
    assert(transfer&&transfer->sender.Score==75&&transfer->recipient.Score==75);
    assert(!stage_credit_transfer(user,client,other,-5));
    assert(!stage_credit_transfer(user,client,user,1));
    assert(stage_admin_credit(other,client,5,conf,true)->Score==55);
    assert(!stage_admin_credit(other,client,5,conf,false));
    auto imported=decode_legacy_rank_export(R"({"data":[{"uid":"AAAAAAAAAAAAAAAAAAAAAAAAAAA=","name":"A","time":3},{"uid":"AAAAAAAAAAAAAAAAAAAAAAAAAAA=","name":"B","time":5}]})",10);
    assert(imported&&imported->size()==1&&imported->front().online_ticks==50000000);
    assert(legacy_rank_duration("1.02:03:04.5")==937845000000LL);
    assert(!legacy_rank_duration("00:60:00")&&!legacy_rank_duration("-00:00:01"));
    assert(legacy_rank_edit(imported->front(),client,"00:01:00",11,conf,true)->online_ticks==600000000);
    RankingCycle cycle;
    auto now=std::chrono::steady_clock::time_point{};
    assert(cycle.start(1,now,std::chrono::minutes{2}));
    auto ticket=cycle.next(now);
    assert(ticket&&ticket->task==RankingCycleTask::afk&&!cycle.next(now));
    assert(cycle.complete(*ticket,true,now));
    assert(!cycle.complete(*ticket,true,now));
    ticket=cycle.next(now);
    assert(ticket&&ticket->task==RankingCycleTask::online_counter);
    assert(cycle.complete(*ticket,false,now)&&!cycle.next(now));
    assert(cycle.next(now+std::chrono::minutes{2}));
    cycle.stop();
    assert(!cycle.next(now+std::chrono::minutes{4}));
}
