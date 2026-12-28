// TS3AudioBot contributors. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_command_dispatcher.h"
#include "mssv/native_json.h"
#include <algorithm>
#include <limits>
#include <set>
namespace mssv {
// Explicit metadata replaces reflection. Special types have higher
// precedence than basic types, matching CommandSystemTypes.TypeOrder.
enum class NativeParameterType:int {
    special=-1,boolean=0,i8,u8,i16,u16,i32,u32,i64,u64,f32,f64,duration,date,text
};
struct NativeCommandUsage {std::u16string syntax,help;};
struct NativeCommandMetadata {
    std::u16string path;
    std::optional<std::u16string> override_help;
    std::vector<NativeCommandUsage> usages;
};
using NativeHandler=NativeCommandDispatcher::Handler;
struct NativeOverload {
    // Omit injected parameters; unwrap optional types before specifying
    // normal parameter priority. Probe must not have external side effects.
    std::vector<NativeParameterType> normal_parameters;
    std::function<std::optional<NativeCommandError>(NativeCommandContext&,std::span<NativeLazyArgument>)> probe;
    NativeHandler invoke;
};
class NativeOverloadSet {
    static constexpr std::size_t max_overloads=128,max_arguments=1024;
    std::vector<NativeOverload> entries_;
    static bool before(const NativeOverload& a,const NativeOverload& b)noexcept{
        auto n=std::min(a.normal_parameters.size(),b.normal_parameters.size());
        for(std::size_t i=0;i<n;++i){
            if(a.normal_parameters[i]!=b.normal_parameters[i])
                return static_cast<int>(a.normal_parameters[i])<static_cast<int>(b.normal_parameters[i]);
        }
        return a.normal_parameters.size()>b.normal_parameters.size();
    }
public:
    bool add(NativeOverload value){
        if(!value.probe||!value.invoke||entries_.size()>=max_overloads||
            value.normal_parameters.size()>max_arguments)return false;
        // Insert after equal-ranked overloads for deterministic order.
        auto at=std::find_if(entries_.begin(),entries_.end(),[&](const auto& e){return before(value,e);});
        entries_.insert(at,std::move(value));return true;
    }
    NativeCommandResult execute(NativeCommandContext& ctx,std::span<NativeLazyArgument> args)const{
        bool missing_context=false;
        for(const auto& entry:entries_){
            if(!ctx.consume())return NativeCommandResult::failure(NativeCommandError::command_error);
            auto error=entry.probe(ctx,args);
            if(!error)return entry.invoke(ctx,args);
            if(*error==NativeCommandError::missing_context)missing_context=true;
            else if(*error!=NativeCommandError::missing_parameter)return NativeCommandResult::failure(*error);
        }
        return NativeCommandResult::failure(missing_context?NativeCommandError::missing_context:NativeCommandError::missing_parameter);
    }
    NativeHandler handler()const{
        return [set=*this](auto& ctx,auto args){return set.execute(ctx,args);};
    }
};
// Typed conversion for explicit native command signatures. A mismatch is
// distinguishable from a failed lazy subcommand (which must propagate).
namespace native_bind {
inline bool whitespace(char16_t c)noexcept{
    return (c>=9&&c<=13)||c==32||c==0x85||c==0xa0||c==0x1680||
        (c>=0x2000&&c<=0x200a)||c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000;
}
inline std::u16string_view trim(std::u16string_view s)noexcept{
    while(!s.empty()&&whitespace(s.front()))s.remove_prefix(1);
    while(!s.empty()&&whitespace(s.back()))s.remove_suffix(1);
    return s;
}
template<class T>requires(std::is_integral_v<T>&&!std::is_same_v<T,bool>)
inline std::optional<T> integer(std::u16string_view text){
    text=trim(text);if(text.empty()||text.size()>64)return {};
    if(text.front()==u'+'){text.remove_prefix(1);if(text.empty()||text.front()<u'0'||text.front()>u'9')return {};}
    auto raw=native_utf16_to_utf8(text);if(!raw)return {};
    T n{};auto parsed=std::from_chars(raw->data(),raw->data()+raw->size(),n);
    if(parsed.ec!=std::errc{}||parsed.ptr!=raw->data()+raw->size())return {};
    return n;
}
template<class T>requires(std::is_integral_v<T>&&!std::is_same_v<T,bool>)
inline std::optional<T> integer(const NativeCommandResult& result){
    if(!result.ok())return {};
    if(auto p=std::get_if<std::int64_t>(&result.value)){
        if(!std::in_range<T>(*p))return {};
        return static_cast<T>(*p);
    }
    auto s=result.text();return s?integer<T>(*s):std::nullopt;
}
// NumberStyles.Number-style decimal subset, invariant decimal/group
// separators, leading or trailing sign, no exponent/NaN/infinity.
inline std::optional<double> decimal(std::u16string_view text){
    text=trim(text);if(text.empty()||text.size()>128)return {};
    bool negative=false,sign=false,point=false,digit=false,group=false;
    if(text.front()==u'+'||text.front()==u'-'){
        sign=true;negative=text.front()==u'-';text.remove_prefix(1);
    }
    if(!text.empty()&&(text.back()==u'+'||text.back()==u'-')){
        if(sign)return {};
        negative=text.back()==u'-';text.remove_suffix(1);
    }
    std::string raw;if(negative)raw+='-';
    for(auto c:text){
        if(c>=u'0'&&c<=u'9'){raw+=static_cast<char>(c);digit=true;group=false;}
        else if(c==u'.'&&!point&&!group){raw+='.';point=true;}
        else if(c==u','&&!point&&digit&&!group)group=true;
        else return {};
    }
    if(!digit||group)return {};
    double n=0;auto p=std::from_chars(raw.data(),raw.data()+raw.size(),n,std::chars_format::fixed);
    if(p.ec!=std::errc{}||p.ptr!=raw.data()+raw.size()||!std::isfinite(n))return {};
    return n;
}
template<class T>requires(std::is_integral_v<T>&&!std::is_same_v<T,bool>)
inline NativeOverload integer_overload(NativeParameterType type,std::function<NativeCommandResult(T)> call){
    return {{type},
        [](auto&,auto args)->std::optional<NativeCommandError>{
            if(args.size()!=1)return NativeCommandError::missing_parameter;
            auto r=args[0].evaluate();if(!r.ok())return r.error;
            return integer<T>(r)?std::nullopt:std::optional(NativeCommandError::missing_parameter);
        },
        [call=std::move(call)](auto&,auto args)->NativeCommandResult{
            if(args.size()!=1||!call)return NativeCommandResult::failure(NativeCommandError::internal_error);
            auto r=args[0].evaluate();if(!r.ok())return r;
            auto n=integer<T>(r);if(!n)return NativeCommandResult::failure(NativeCommandError::missing_parameter);
            return call(*n);
        }};
}
} // namespace native_bind
// Bound arguments are factories evaluated in each invocation, with lazy
// forwarding of supplied arguments. The command must be an admitted
// handler (rights checks belong to the dispatcher/owner).
class NativeAppliedCommand {
    NativeHandler handler_;
    std::vector<std::function<NativeCommandResult(NativeCommandContext&)>> bound_;
public:
    explicit NativeAppliedCommand(NativeHandler handler):handler_(std::move(handler)){}
    bool bind(std::function<NativeCommandResult(NativeCommandContext&)> arg){
        if(!arg||bound_.size()>=1024)return false;
        bound_.push_back(std::move(arg));return true;
    }
    NativeCommandResult execute(NativeCommandContext& ctx,std::span<NativeLazyArgument> incoming)const{
        if(!handler_||incoming.size()>1024-bound_.size()||!ctx.consume())
            return NativeCommandResult::failure(NativeCommandError::command_error);
        std::vector<NativeLazyArgument> merged;merged.reserve(bound_.size()+incoming.size());
        for(const auto& b:bound_)merged.emplace_back([&ctx,p=&b]{return (*p)(ctx);});
        for(auto& a:incoming)merged.emplace_back([p=&a]{return p->evaluate();});
        return handler_(ctx,merged);
    }
};
struct NativeCommandRegistration {NativeCommandMetadata metadata;NativeHandler handler;};
struct NativeCommandBag {
    std::vector<NativeCommandRegistration> commands;
    std::vector<std::u16string> additional_rights;
    // Register into a fresh staging dispatcher; discard it on failure.
    bool register_into(NativeCommandDispatcher& dispatcher)const{
        for(const auto& command:commands)
            if(!dispatcher.register_handler(command.metadata.path,command.handler))return false;
        return true;
    }
};
// Object selection is explicitly limited to the public serialized object
// fields supplied by the owner; no C++ reflection or private access.
class NativePickedResult {
    NativeJson source_;
    std::string property_;
    bool picked_=false,missing_=false;
    std::optional<NativeJson> result_;
public:
    NativePickedResult(NativeJson value,std::string property):source_(std::move(value)),property_(std::move(property)){}
    bool resolve(){
        if(picked_)return !missing_;
        if(property_.empty()||std::holds_alternative<std::nullptr_t>(source_.value))result_=source_;
        else if(auto p=source_.member(property_))result_=*p;
        else missing_=true;
        picked_=true;return !missing_;
    }
    const NativeJson* content()const noexcept{return result_?&*result_:nullptr;}
};
}
