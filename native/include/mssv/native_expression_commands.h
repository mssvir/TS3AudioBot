// TS3AudioBot contributors. Licensed under OSL-3.0.
// Concrete pure MainCommands, shared by TS command and authenticated API
// dispatchers. No shell, external execution or ambient rights bypass.
#pragma once
#include "mssv/native_command_binding.h"
#include "mssv/native_command_extensions.h"
#include <random>
namespace mssv {
namespace expression_detail {
using R=NativeCommandResult;
using E=NativeCommandError;
using Args=std::span<NativeLazyArgument>;
inline R fail(E e=E::command_error){return R::failure(e);}
inline R take(Args args){
    if(args.size()<2)return fail(E::missing_parameter);
    if(args.size()>4)return fail();
    auto count_value=args[0].evaluate();if(!count_value.ok())return count_value;
    auto count=native_bind::integer<std::int32_t>(count_value);
    if(!count||*count<0)return fail();
    std::int32_t start=0;
    if(args.size()>2){
        auto r=args[1].evaluate();if(!r.ok())return r;
        auto n=native_bind::integer<std::int32_t>(r);if(!n||*n<0)return fail();start=*n;
    }
    std::u16string delimiter=u" ";
    if(args.size()==4){
        auto r=native_command_to_string(args[2].evaluate());if(!r.ok())return r;
        delimiter=*r.text();
    }
    auto r=native_command_to_string(args.back().evaluate());if(!r.ok())return r;
    auto text=*r.text();if(text.size()>65536||delimiter.size()>65536)return fail();
    const bool whitespace=args.size()!=4||delimiter.empty();
    std::vector<std::u16string_view> tokens;
    for(;;){
        std::size_t pos;
        if(whitespace){
            auto it=std::find_if(text.begin(),text.end(),native_bind::whitespace);
            pos=it==text.end()?text.npos:static_cast<std::size_t>(it-text.begin());
        }else pos=text.find(delimiter);
        tokens.push_back(text.substr(0,pos));
        if(pos==text.npos)break;
        text.remove_prefix(pos+(whitespace?1:delimiter.size()));
    }
    auto offset=static_cast<std::size_t>(start),n=static_cast<std::size_t>(*count);
    if(offset>tokens.size()||n>tokens.size()-offset)return fail();
    std::u16string out;
    for(std::size_t i=0;i<n;++i){
        const auto token=tokens[offset+i];
        const auto join=i?delimiter.size():0;
        if(join>65536-out.size()||token.size()>65536-out.size()-join)return fail();
        if(i)out+=delimiter;
        out+=token;
    }
    return {std::move(out),{}};
}
inline R condition(Args args){
    if(args.size()<4)return fail(E::missing_parameter);
    if(args.size()>5)return fail();
    std::array<std::u16string,3> text;
    for(std::size_t i=0;i<3;++i){
        auto r=native_command_to_string(args[i].evaluate());if(!r.ok())return r;
        text[i]=*r.text();
    }
    auto a=native_bind::decimal(text[0]),b=native_bind::decimal(text[2]);
    double x,y;
    if(a&&b){x=*a;y=*b;}
    else{x=text[0]<text[2]?-1.:text[0]>text[2]?1.:0.;y=0.;}
    bool yes;
    if(text[1]==u"<")yes=x<y;
    else if(text[1]==u">")yes=x>y;
    else if(text[1]==u"<=")yes=x<=y;
    else if(text[1]==u">=")yes=x>=y;
    else if(text[1]==u"==")yes=std::abs(x-y)<1e-6;
    else if(text[1]==u"!=")yes=std::abs(x-y)>1e-6;
    else return fail();
    if(yes)return args[3].evaluate();
    return args.size()==5?args[4].evaluate():R{};
}
}
using NativeExpressionRandom=std::function<std::int32_t(std::int32_t,std::int32_t)>;
inline bool native_register_expression_commands(NativeCommandDispatcher& d,NativeExpressionRandom random={}){
    using namespace expression_detail;
    // Non-cryptographic, owner-local random state. No shared global RNG.
    if(!random){
        std::random_device device;
        std::seed_seq seed{device(),device(),device(),device()};
        random=[engine=std::mt19937_64(seed)](std::int32_t a,std::int32_t b)mutable{
            return std::uniform_int_distribution<std::int32_t>(a,b-1)(engine);
        };
    }
    if(!d.register_handler(u"take",[](auto&,Args a){return take(a);}))return false;
    if(!d.register_handler(u"if",[](auto&,Args a){return condition(a);}))return false;
    if(!d.register_handler(u"rng",[random=std::move(random)](auto&,Args a)->R{
        if(a.size()>2)return fail();
        std::array<std::int32_t,2> n{};
        for(std::size_t i=0;i<a.size();++i){
            auto r=a[i].evaluate();if(!r.ok())return r;
            auto value=native_bind::integer<std::int32_t>(r);if(!value)return fail();
            n[i]=*value;
        }
        std::int32_t low=0,high=100;
        if(a.size()==1){high=n[0];if(high<=0)return fail();}
        if(a.size()==2){low=std::min(n[0],n[1]);high=std::max(n[0],n[1]);}
        auto value=low==high?low:random(low,high);
        if(value<low||(low!=high&&value>=high))return fail(E::internal_error);
        return {static_cast<std::int64_t>(value),{}};
    }))return false;
    if(!d.register_handler(u"eval",[&d](NativeCommandContext& ctx,Args a)->R{
        if(a.empty())return fail(E::missing_parameter);
        auto r=a[0].evaluate();if(!r.ok()||std::holds_alternative<std::monostate>(r.value))return r;
        r=native_command_to_string(std::move(r));if(!r.ok())return r;
        return d.execute_with_arguments(*r.text(),ctx,a.subspan(1));
    }))return false;
    if(!d.register_handler(u"param",[](NativeCommandContext& ctx,Args a)->R{
        if(a.size()!=1)return fail(E::missing_parameter);
        auto r=a[0].evaluate();if(!r.ok())return r;
        auto index=native_bind::integer<std::int32_t>(r);if(!index)return fail();
        if(!ctx.alias_active)return fail(E::missing_context);
        if(*index<0)return {};
        return ctx.alias_argument(static_cast<std::size_t>(*index));
    }))return false;
    if(!d.register_handler(u"xecute",[](auto&,Args a)->R{
        for(auto& arg:a){auto r=arg.evaluate();if(!r.ok())return r;}
        return {};
    }))return false;
    return true;
}
}
