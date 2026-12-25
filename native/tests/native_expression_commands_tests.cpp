// Source-only deterministic command/overload fixtures based on BotCommandTests.
#include "mssv/native_expression_commands.h"
#include <cassert>
using namespace mssv;
namespace {
using R=NativeCommandResult;using E=NativeCommandError;
using Args=std::span<NativeLazyArgument>;
R text(std::u16string s){return {std::move(s),{}};}
void cases(){
    NativeCommandDispatcher d;
    unsigned effects=0;
    assert(native_register_expression_commands(d,[](auto low,auto high){return high-1<low?low:high-1;}));
    assert(d.register_handler(u"echo",[](auto&,Args a)->R{
        if(a.empty())return R::failure(E::missing_parameter);
        auto r=a[0].evaluate();if(!r.ok())return r;
        if(auto t=std::get_if<NativeTailString>(&r.value))return text(t->tail);
        return native_command_to_string(std::move(r));
    }));
    assert(d.register_handler(u"effect",[&](auto&,Args){++effects;return text(u"effect");}));
    assert(d.register_handler(u"help",[](auto&,Args){return text(u"help");}));
    assert(d.register_alias(u"alias",u"!echo (!param 0)"));
    assert(d.register_alias(u"twice",u"!xecute (!param 0) (!param 0)"));
    assert(d.register_alias(u"cycle",u"!cycle"));
    assert(d.register_handler(u"one",[](auto&,Args){return text(u"ONE");}));
    assert(d.register_handler(u"two",[](auto&,Args){return text(u"TWO");}));
    assert(d.register_handler(u"optional",[](auto&,Args a)->R{
        if(a.empty())return text(u"NULL");
        auto r=a.front().evaluate();if(!r.ok())return r;return text(u"NOT NULL");
    }));
    NativeOverloadSet overload;
    assert(overload.add(native_bind::integer_overload<std::int32_t>(NativeParameterType::i32,
        [](auto){return text(u"INT");})));
    assert(overload.add({{NativeParameterType::text},[](auto&,Args a)->std::optional<E>{
        if(a.size()!=1)return E::missing_parameter;
        return a[0].evaluate().error;
    },[](auto&,Args){return text(u"STRING");}}));
    assert(d.register_handler(u"overlord",overload.handler()));
    NativeOverloadSet wide;
    assert(wide.add(native_bind::integer_overload<std::int64_t>(NativeParameterType::i64,[](auto){return text(u"LONG");})));
    assert(wide.add(native_bind::integer_overload<std::int32_t>(NativeParameterType::i32,[](auto){return text(u"INT");})));
    assert(d.register_handler(u"wide",wide.handler()));
    assert(d.register_handler(u"three a",[](auto&,Args){return R{};}));
    assert(d.register_handler(u"three b",[](auto&,Args){return R{};}));
    d.seal();
    NativeCommandContext ctx;
    ctx.authorize=[](auto){return true;};
    auto call=[&](std::u16string_view input){ctx.remaining_complexity=128;return d.execute(input,ctx);};
    auto eq=[&](std::u16string_view input,std::u16string_view value){auto r=call(input);assert(r.ok()&&r.text()==value);};
    auto bad=[&](std::u16string_view input){assert(!call(input).ok());};
    eq(u"!help",u"help");eq(u"!h",u"help");eq(u"!eval !h",u"help");bad(u"!");
    for(int i=0;i<1000;++i){auto r=call(u"!rng -10 100");assert(r.ok()&&std::get<std::int64_t>(r.value)==99);}
    assert(std::get<std::int64_t>(call(u"!rng 5 5").value)==5);bad(u"!rng 0");
    bad(u"!take");eq(u"!take 1 text",u"text");bad(u"!take 2 text");bad(u"!take -1 text");
    eq(u"!take 1 \"no more text\"",u"no");eq(u"!take 2 \"no more text\"",u"no more");
    eq(u"!take 1 1 \"no more text\"",u"more");eq(u"!take 2 1 \"no more text\"",u"more text");
    bad(u"!take 2 -1 \"no more text\"");eq(u"!take 1 0 x text",u"te");eq(u"!take 1 1 x text",u"t");
    eq(u"!take 1 0 z text",u"text");bad(u"!take 1 1 z text");eq(u"!take 0 text",u"");
    eq(u"!take 0 0 text",u"");eq(u"!take 0 0 z text",u"");bad(u"!take 2147483647 2147483647 text");
    bad(u"!if a == a");bad(u"!if a == b");eq(u"!if a == a text",u"text");
    auto null=call(u"!if a == b text");assert(null.ok()&&std::holds_alternative<std::monostate>(null.value));
    eq(u"!if a == b text other",u"other");eq(u"!if 1 == 1 text other",u"text");
    eq(u"!if 1 == 2 text other",u"other");eq(u"!if 1.0 == 1 text other",u"text");
    eq(u"!if 1.0 == 1.1 text other",u"other");eq(u"!if a == a text (!)",u"text");bad(u"!if a == b text (!)");
    eq(u"!if a == a text (!effect)",u"text");assert(effects==0);
    eq(u"!echo a",u"a");eq(u"!echo a b",u"a b");eq(u"!echo a \" b",u"a");eq(u"!echo a b 1",u"a b 1");
    eq(u"!one",u"ONE");eq(u"!two",u"TWO");eq(u"!echo TEST",u"TEST");
    // Added eval creates a new IC3 competitor for "e", so use exact echo
    // in the nested cases rather than assume the old isolated registry.
    eq(u"!optional",u"NULL");eq(u"!optional 1",u"NOT NULL");bad(u"!echo");
    eq(u"!echo (!echo TEST)",u"TEST");eq(u"!echo (!two)",u"TWO");
    eq(u"!optional (!echo TEST)",u"NOT NULL");eq(u"!(!echo one)",u"ONE");
    eq(u"!overlord 1",u"INT");eq(u"!overlord a",u"STRING");bad(u"!overlord");
    eq(u"!overlord (!effect)",u"STRING");assert(effects==1);
    eq(u"!alias TEST",u"TEST");assert(call(u"!twice (!effect)").ok()&&effects==2);
    eq(u"!eval !echo \"(!effect)\"",u"(!effect)");assert(effects==2);
    bad(u"!cycle");assert(!ctx.alias_active&&ctx.alias_arguments.empty()&&ctx.reentry_depth==0);
    ctx.authorize=[](auto right){return right!=u"cmd.effect"&&right!=u"cmd.echo";};
    bad(u"!alias TEST");bad(u"!eval !echo TEST");bad(u"!xecute (!effect)");assert(effects==2);
    ctx.authorize=[](auto){return true;};ctx.filter=CommandFilter::exact;
    bad(u"!wide");bad(u"!wide \"\"");bad(u"!wide string");eq(u"!wide 42",u"INT");eq(u"!wide 4200000000000",u"LONG");
    bad(u"!three");bad(u"!three \"\"");bad(u"!three c");assert(call(u"!three a").ok()&&call(u"!three b").ok());
    assert(native_bind::integer<std::int32_t>(u" +42 ")==42);
    assert(!native_bind::integer<std::int32_t>(u"2147483648"));
    assert(!native_bind::integer<std::int32_t>(u"+-1"));
    assert(native_bind::decimal(u"1,000.50")==1000.5);
    assert(!native_bind::decimal(u"NaN")&&!native_bind::decimal(u"1e9"));
}
}
int main(){cases();}
