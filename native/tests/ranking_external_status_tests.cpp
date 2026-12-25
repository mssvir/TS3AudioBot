// Source-only deterministic external wire and welcome checks.
#include "mssv/ranking_external_status.h"
#include "mssv/ranking_welcome.h"
#include <cassert>
using namespace mssv::ranking;
int main() {
    assert(battlemetrics_endpoint("123")->ends_with("/123?include=player"));
    assert(!battlemetrics_endpoint("../123"));
    auto status=battlemetrics_decode(200,R"({"data":{"attributes":{"players":10,"maxPlayers":50,"rank":2,"status":"online"}}})");
    assert(status&&status->players==10);
    assert(battlemetrics_channel_name("The Front",*status)=="The Front - Players: (10 / 50) | online");
    assert(!battlemetrics_decode(500,"{}"));
    assert(!battlemetrics_decode(200,R"({"data":{"attributes":{"players":-1,"maxPlayers":50,"rank":2,"status":"online"}}})"));
    assert(crypto_endpoint(Asset::gold)->ends_with("cry=GOLD"));
    assert(crypto_channel_name(200," 123.45\n")=="123.45 USD");
    assert(!crypto_channel_name(200,"[url]bad"));
    auto votes=decode_voters(200,R"({"voters":[{"steamid":"1234","nickname":"Alice","votes":"20"}]})");
    assert(votes&&votes->size()==1&&votes->front().votes==20);
    assert(!decode_voters(503,R"({"voters":[]})"));
    RankingClient a{ClientId{1},ClientDbId{1},ChannelId{2},
        Uid{"AAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Alice","DE",{ServerGroupId{8},ServerGroupId{132}},true,{}};
    RankingClient b{ClientId{2},ClientDbId{2},ChannelId{2},
        Uid{"BAAAAAAAAAAAAAAAAAAAAAAAAAA="},"Bob","US",{ServerGroupId{7}},true,{}};
    std::array groups{ServerGroupId{132},ServerGroupId{133},ServerGroupId{134},ServerGroupId{135}};
    auto change=vote_group_change(a,20,true,groups);
    assert(change&&change->add==ServerGroupId{135}&&change->remove.size()==1);
    assert(!vote_group_change(a,{},false,groups));
    auto removal=vote_group_change(a,{},true,groups);
    assert(removal&&removal->remove.size()==1&&!removal->add);
    std::array clients{a,b};
    auto message=welcome_message(clients,ClientId{1},ServerGroupId{11},ServerGroupId{8},ServerGroupId{23});
    assert(message&&message->text.find(" - Bob\n")!=std::string::npos);
    assert(!welcome_message(clients,ClientId{2},ServerGroupId{11},ServerGroupId{8},ServerGroupId{23}));
}
