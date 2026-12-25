// Native end-to-end rights TOML, OR match and dispatcher source fixtures.
#include "mssv/native_rights_command_gate.h"
#include <cassert>
using namespace mssv;
namespace {
constexpr std::array<std::string_view,6> names{"cmd.bot.list","cmd.help","cmd.bot.info","cmd.play","cmd.stop","cmd.extra"};
constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
constexpr std::string_view other="BBBBBBBBBBBBBBBBBBBBBBBBBBA=";
constexpr auto nested=R"TOML(
"+" = ["cmd.bot.list", "cmd.help"]
[ "$read" ]
"+" = ["cmd.bot.list"]
[[rule]]
useruid = ["AAAAAAAAAAAAAAAAAAAAAAAAAAA="]
"+" = ["cmd.bot.info"]
"-" = ["cmd.bot.list"]
[[rule.rule]]
isapi = true
"+" = ["cmd.play"]
"-" = ["cmd.bot.info"]
[[rule]]
useruid = ["AAAAAAAAAAAAAAAAAAAAAAAAAAA="]
include = ["$read"]
"+" = ["cmd.stop", "cmd.help"]
"-" = ["cmd.help"]
)TOML";
constexpr auto disjunction=R"TOML(
"+" = ["cmd.bot.list", "cmd.help"]
[[rule]]
useruid = ["AAAAAAAAAAAAAAAAAAAAAAAAAAA="]
isapi = false
"+" = ["cmd.bot.info"]
"-" = ["cmd.bot.list"]
[[rule.rule]]
isapi = true
"+" = ["cmd.play"]
"-" = ["cmd.bot.info"]
)TOML";
void managed_fixtures(){
    using P=NativeRightsPolicy<>;
    NativeRightsContext c;c.is_api=true;c.client_uid=uid;
    auto a=P::load(nested,names,{},{});assert(a);
    assert(a->evaluate(c)==P::Mask(1|2|8|16));
    c.client_uid=other;assert(a->evaluate(c)==P::Mask(1|2));
    auto b=P::load(disjunction,names,{},{});assert(b);
    c.client_uid=uid;assert(b->evaluate(c)==P::Mask(2|8));
    c.client_uid=other;assert(b->evaluate(c)==P::Mask(1|2));
    c.is_api=false;assert(b->evaluate(c)==P::Mask(2|4)); // OR, not AND
    c.is_api.reset();assert(!b->evaluate(c));
}
void policy_admission(){
    using P=NativeRightsPolicy<>;
    constexpr std::array<std::string_view,3> commands{"cmd.help","cmd.help.play","cmd.stop"};
    auto p=P::load("\"+\" = \"cmd.help.*\"",commands,{},{});assert(p);
    NativeRightsContext ctx;ctx.is_api=false;
    assert(p->evaluate(ctx)==P::Mask(3));
    const std::array<std::string_view,4> ambiguous{"cmd.help","cmd.help.play","cmd.stop","cmd.helpful"};
    assert(!P::load("\"+\" = \"cmd.help.*\"",ambiguous,{},{}));
    for(auto raw:{"\"+\"=[\"unknown\"]","bogus=true","\"+\"=[\"cmd.help\"]\n\"+\"=[\"cmd.stop\"]",
        "[[rule]]\nisapi=\"true\"","[\"$x\"]\ninclude=[\"$x\"]","[[rule]]\ninclude=[\"$missing\"]"})
        assert(!P::load(raw,commands,{},{}));
    auto ip=native_rights_numeric_ip("127.0.0.1");
    auto v6=native_rights_numeric_ip("fe80::1%2");
    assert(ip&&ip->family==NativeRightsIp::Family::v4&&ip->bytes[0]==127&&ip->bytes[3]==1);
    assert(v6&&v6->family==NativeRightsIp::Family::v6&&v6->scope_id==2);
    for(auto raw:{"localhost","127.1","127.0.0.1%2","::1%eth0","::1%0","::1%","1.2.3.4:80"})
        assert(!native_rights_numeric_ip(raw));
}
void dispatch(){
    NativeCommandDispatcher d;unsigned invoked=0;
    assert(d.register_handler(u"help",[](auto&,auto){return NativeCommandResult{std::u16string(u"help"),{}};}));
    assert(d.register_handler(u"stop",[&](auto&,auto){++invoked;return NativeCommandResult{};}));
    d.seal();
    const std::array<std::string_view,2> registered{"cmd.help","cmd.stop"};
    NativeRightsCommandGate gate;
    assert(gate.reload(R"POL(
"+"=["cmd.help","cmd.stop"]
[[rule]]
groupid=[7]
"-"=["cmd.stop"]
)POL",registered));
    NativeClientCall c;c.client_uid=ts::catalog::Uid{std::string(uid)};
    c.client_id=ts::catalog::ClientId{1};c.database_id=ts::catalog::ClientDbId{2};
    c.visibility=ts::catalog::TextMessageTargetMode::Private;c.text_message=u"!stop";
    NativeRightsCommandGate::Evidence evidence{};
    assert(!gate.execute_ts(d,c,{},evidence,true,128).ok()&&invoked==0); // incomplete group data
    c.server_groups=std::vector<std::uint64_t>{7};
    assert(!gate.execute_ts(d,c,{},evidence,true,128).ok()&&invoked==0);
    c.server_groups=std::vector<std::uint64_t>{8};
    assert(!gate.execute_ts(d,c,{},evidence,false,128).ok()&&invoked==0);
    assert(gate.execute_ts(d,c,{},evidence,true,128).ok()&&invoked==1);
    c.text_message=u"!help";assert(gate.execute_ts(d,c,{},evidence,true,128).text()==u"help");
    auto peer=*native_rights_numeric_ip("127.0.0.1");
    assert(gate.reload(R"POL(
"+"=["cmd.help"]
[[rule]]
ip=["127.0.0.1"]
"+"=["cmd.stop"]
)POL",registered));
    auto rights=gate.api_rights(peer);auto api=NativeApiCall::anonymous();
    assert(rights(api,u"cmd.help")&&rights(api,u"cmd.stop"));
    auto remote=gate.api_rights(*native_rights_numeric_ip("192.0.2.1"));
    assert(remote(api,u"cmd.help")&&!remote(api,u"cmd.stop"));
    // No implicit localhost administration; grants come only from policy.
    assert(gate.reload("\"+\"=[\"cmd.help\"]",registered));
    assert(!gate.api_rights(peer)(api,u"cmd.stop"));
    assert(gate.reload("\"+\"=[\"cmd.help\"]\n[[rule]]\napitoken=[\"synthetic\"]\n\"-\"=[\"cmd.help\"]",registered));
    assert(!gate.api_rights(peer)(api,u"cmd.help"));
    assert(!gate.reload("unknown=true",registered)&&!gate.ready());
    assert(!gate.execute_ts(d,c,{},evidence,true,128).ok());
}
void permissions(){
    using P=NativeRightsPolicy<>;
    constexpr std::array<std::string_view,1> registered{"cmd.help"};
    auto p=P::load("\"+\"=\"cmd.help\"\n[[rule]]\nperm=[\"b_fixture >= 2\"]\n\"-\"=\"cmd.help\"",registered,
        [](auto name)->std::optional<std::uint32_t>{return name=="b_fixture"?std::optional<std::uint32_t>(42):std::nullopt;},{});
    assert(p&&p->needed_permissions()==std::vector<std::uint32_t>{42});
    NativeRightsContext c;c.is_api=false;P::Evidence e{};
    assert(!p->evaluate_complete(c,e));e.permissions=true;
    std::array<PermissionValue,1> values{{{42,2}}};c.permissions=values;
    assert(p->evaluate_complete(c,e)->none());
    values[0].value=1;assert(p->evaluate_complete(c,e)->test(0));
}
}
int main(){managed_fixtures();policy_admission();dispatch();permissions();}
