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
