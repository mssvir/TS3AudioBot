// TS3AudioBot - An advanced Musicbot for Teamspeak 3
// Copyright (C) 2017 TS3AudioBot contributors
// Native command execution foundation, based on CommandManager, CommandGroup,
// RootCommand, ResultCommand, LazyCommand, AliasCommand and BotCommand.
// Licensed under the Open Software License v. 3.0.
#pragma once
#include "mssv/native_command_parser.h"
#include "mssv/native_command_filter.h"
#include "mssv/native_json.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mssv {
enum class NativeCommandError : std::uint8_t {
    unknown=0, internal_error=1, unauthorized=2,
    command_error=10, missing_rights=11, ambiguous_call=12,
    missing_parameter=13, no_return_match=14, function_not_found=15,
    not_supported=16, missing_context=17
};
struct NativeTailString {std::u16string content,tail;};
// Owned raw API value and independent chat display. No reflection or
// implicit reparsing of the display string as JSON.
struct NativeStructuredResult {NativeJson raw;std::optional<std::u16string> display;};
using NativeCommandValue=std::variant<std::monostate,std::u16string,NativeTailString,std::int64_t,double,bool,NativeStructuredResult>;
struct NativeCommandResult {
    NativeCommandValue value{};
    std::optional<NativeCommandError> error;
    [[nodiscard]] static NativeCommandResult failure(NativeCommandError e){return {{},e};}
    [[nodiscard]] bool ok()const noexcept{return !error;}
    // Group names must be actual text, not an implicit conversion of an
    // arbitrary wrapped result. Numeric/object conversion is a later binder.
    [[nodiscard]] std::optional<std::u16string_view> text()const noexcept{
        if(!ok())return {};
        if(auto p=std::get_if<std::u16string>(&value))return *p;
        if(auto p=std::get_if<NativeTailString>(&value))return p->content;
        if(auto p=std::get_if<NativeStructuredResult>(&value);p&&p->display)return *p->display;
        if(std::holds_alternative<std::monostate>(value))return std::u16string_view{};
        return {};
    }
};
class NativeLazyArgument {
    std::function<NativeCommandResult()> evaluate_;
    std::optional<NativeCommandResult> result_;
    bool running_=false;
public:
    explicit NativeLazyArgument(std::function<NativeCommandResult()> evaluate):evaluate_(std::move(evaluate)){}
    NativeLazyArgument(const NativeLazyArgument&)=delete;
    NativeLazyArgument& operator=(const NativeLazyArgument&)=delete;
    NativeLazyArgument(NativeLazyArgument&&)=default;
    NativeLazyArgument& operator=(NativeLazyArgument&&)=default;
    [[nodiscard]] NativeCommandResult evaluate(){
        if(result_)return *result_;
        if(running_||!evaluate_)return NativeCommandResult::failure(NativeCommandError::internal_error);
        running_=true;
        try{
            auto r=evaluate_();
            running_=false;
            if(r.ok())result_=r;
            return r;
        }catch(...){running_=false;return NativeCommandResult::failure(NativeCommandError::internal_error);}
    }
};
struct NativeCommandContext {
    using Authorization=std::function<bool(std::u16string_view)>;
    Authorization authorize;
    CommandFilter filter=CommandFilter::ic3;
    std::size_t remaining_complexity=128;
    std::span<NativeLazyArgument> alias_arguments{};
    bool alias_active=false;
    std::size_t reentry_depth=0;
    // Set only by authenticated adapters. No command argument can set
    // either field. In-process fixtures may supply an explicit principal.
    enum class Origin {unspecified,teamspeak,api};
    Origin origin=Origin::unspecified;
    std::optional<std::string> invoker_uid;
    [[nodiscard]] bool consume()noexcept{
        if(!remaining_complexity)return false;
        --remaining_complexity;return true;
    }
    [[nodiscard]] NativeCommandResult alias_argument(std::size_t i){
        if(!alias_active)return NativeCommandResult::failure(NativeCommandError::missing_context);
        if(i>=alias_arguments.size())return {};
        // Arguments are evaluated in the calling scope, not the current
        // alias's parameter environment (avoid self-referential param).
        auto prior=alias_arguments;
        struct Restore {
            NativeCommandContext& ctx;std::span<NativeLazyArgument> args;
            ~Restore(){ctx.alias_arguments=args;ctx.alias_active=true;}
        } restore{*this,prior};
        alias_arguments={};alias_active=false;
        return prior[i].evaluate();
    }
};
// Register all handlers before executing. A sealed registry is immutable;
// context, handler state, callback lifetimes and asynchronous service work
// must be owned and serialized by the caller. No ambient rights bypass.
class NativeCommandDispatcher final {
public:
    using Handler=std::function<NativeCommandResult(NativeCommandContext&,std::span<NativeLazyArgument>)>;
    static constexpr std::size_t max_path=256,max_entries=4096,max_depth=64;
    NativeCommandDispatcher()=default;
    NativeCommandDispatcher(const NativeCommandDispatcher&)=delete;
    NativeCommandDispatcher& operator=(const NativeCommandDispatcher&)=delete;
    [[nodiscard]] bool register_handler(std::u16string_view path,Handler handler){
        if(!handler||sealed_||!valid_path(path)||entries_>=max_entries)return false;
        auto* n=ensure_path(path);
        if(n->handler||n->alias)return false;
        n->right=right_for(path);
        n->handler=std::move(handler);++entries_;return true;
    }
    [[nodiscard]] bool register_alias(std::u16string_view path,std::u16string_view command){
        if(sealed_||!valid_path(path)||entries_>=max_entries)return false;
        auto ast=NativeCommandParser::parse(command);
        if(!ast)return false;
        auto* n=ensure_path(path);
        if(n->handler||n->alias)return false;
        // Require an explicit alias right in addition to the target right.
        // This is a conservative departure from the legacy alias path.
        n->right=right_for(path);
        n->alias=std::move(ast);++entries_;return true;
    }
    void seal()noexcept{sealed_=true;}
    [[nodiscard]] NativeCommandResult execute(std::u16string_view request,NativeCommandContext& ctx)const{
        if(!sealed_||!ctx.authorize)return NativeCommandResult::failure(NativeCommandError::unauthorized);
        try{
            auto ast=NativeCommandParser::parse(request);
            if(!ast)return NativeCommandResult::failure(NativeCommandError::command_error);
            return execute_ast(*ast,ctx);
        }catch(...){return NativeCommandResult::failure(NativeCommandError::internal_error);}
    }
    // Only admitted parsers construct an AST. No raw request bypasses rights.
    [[nodiscard]] NativeCommandResult execute_ast(const CommandAst& ast,NativeCommandContext& ctx)const{
        return execute_ast_with_arguments(ast,ctx,{});
    }
    // eval forwards the original lazy values, never builds new command text
    // out of argument strings. Reentrant executions share the rights/budget.
    [[nodiscard]] NativeCommandResult execute_ast_with_arguments(const CommandAst& ast,NativeCommandContext& ctx,
        std::span<NativeLazyArgument> extra)const{
        if(!sealed_||!ctx.authorize)return NativeCommandResult::failure(NativeCommandError::unauthorized);
        if(ctx.reentry_depth>=16||extra.size()>1024||!ctx.consume())
            return NativeCommandResult::failure(NativeCommandError::command_error);
        ++ctx.reentry_depth;
        struct Restore{std::size_t& depth;~Restore(){--depth;}} restore{ctx.reentry_depth};
        try{return evaluate(ast,ast.root,ctx,0,false,extra);}
        catch(...){return NativeCommandResult::failure(NativeCommandError::internal_error);}
    }
    [[nodiscard]] NativeCommandResult execute_with_arguments(std::u16string_view request,NativeCommandContext& ctx,
        std::span<NativeLazyArgument> extra)const{
        if(!sealed_||!ctx.authorize)return NativeCommandResult::failure(NativeCommandError::unauthorized);
        try{
            auto ast=NativeCommandParser::parse(request);
            if(!ast)return NativeCommandResult::failure(NativeCommandError::command_error);
            return execute_ast_with_arguments(*ast,ctx,extra);
        }catch(...){return NativeCommandResult::failure(NativeCommandError::internal_error);}
    }
private:
    struct Node{
        std::u16string name,right;
        Handler handler;
        std::optional<CommandAst> alias;
        std::vector<std::unique_ptr<Node>> children;
    };
    Node root_;
    std::size_t entries_=0;
    bool sealed_=false;
    static bool valid_path(std::u16string_view path)noexcept{
        if(path.empty()||path.size()>max_path||path.front()==u' '||path.back()==u' ')return false;
        bool space=false;
        for(auto c:path){
            if(c==u' '){if(space)return false;space=true;continue;}
            if(!((c>=u'a'&&c<=u'z')||(c>=u'0'&&c<=u'9')))return false;
            space=false;
        }
        return true;
    }
    static std::u16string right_for(std::u16string_view path){
        std::u16string right=u"cmd.";
        for(auto c:path)right.push_back(c==u' '?u'.':c);
        return right;
    }
    Node* ensure_path(std::u16string_view path){
        auto* node=&root_;
        while(!path.empty()){
            auto split=path.find(u' ');
            auto segment=path.substr(0,split);
            Node* next=nullptr;
            for(auto& child:node->children)if(child->name==segment){next=child.get();break;}
            if(!next){
                auto child=std::make_unique<Node>();
                child->name=segment;
                next=child.get();
                node->children.push_back(std::move(child));
            }
            node=next;
            if(split==path.npos)break;
            path.remove_prefix(split+1);
        }
        return node;
    }
    [[nodiscard]] NativeCommandResult evaluate(const CommandAst& ast,const CommandAstNode& n,
        NativeCommandContext& ctx,std::size_t depth,bool tail,std::span<NativeLazyArgument> extra={})const{
        if(depth>=max_depth)return NativeCommandResult::failure(NativeCommandError::command_error);
        if(n.kind!=CommandAstKind::command){
            if(tail)return {NativeTailString{std::u16string(ast.value(n)),std::u16string(ast.tail(n))},{}};
            return {std::u16string(ast.value(n)),{}};
        }
        std::size_t tail_start=n.parameters.size();
        while(tail_start>1&&n.parameters[tail_start-1].kind==CommandAstKind::free_string)--tail_start;
        std::vector<NativeLazyArgument> args;
        if(n.parameters.size()>1024-extra.size())return NativeCommandResult::failure(NativeCommandError::command_error);
        args.reserve(n.parameters.size()+extra.size());
        for(std::size_t i=0;i<n.parameters.size();++i){
            const auto* param=&n.parameters[i];
            args.emplace_back([this,&ast,&ctx,param,depth,i,tail_start]{
                return evaluate(ast,*param,ctx,depth+1,i>=tail_start);
            });
        }
        for(auto& argument:extra)args.emplace_back([p=&argument]{return p->evaluate();});
        return dispatch(root_,args,ctx,depth+1);
    }
    [[nodiscard]] NativeCommandResult dispatch(const Node& n,std::span<NativeLazyArgument> args,
        NativeCommandContext& ctx,std::size_t depth)const{
        if(depth>=max_depth||!ctx.consume())return NativeCommandResult::failure(NativeCommandError::command_error);
        if(!n.children.empty()){
            NativeCommandResult query;
            if(!args.empty())query=args.front().evaluate();
            if(!query.ok())return query;
            auto name=query.text();
            if(!name)return NativeCommandResult::failure(NativeCommandError::no_return_match);
            std::vector<std::u16string_view> names;
            names.reserve(n.children.size()+1);
            for(const auto& child:n.children)names.push_back(child->name);
            const bool has_default=static_cast<bool>(n.handler)||n.alias.has_value();
            if(has_default)names.emplace_back();
            auto selected=select_command_group(names,*name,ctx.filter);
            if(selected.status==CommandSelectionStatus::unsupported)
                return NativeCommandResult::failure(NativeCommandError::not_supported);
            if(selected.status!=CommandSelectionStatus::selected)
                return NativeCommandResult::failure(NativeCommandError::ambiguous_call);
            auto rest=args.empty()?args:args.subspan(1);
            if(selected.index<n.children.size())return dispatch(*n.children[selected.index],rest,ctx,depth+1);
            if(!has_default)return NativeCommandResult::failure(NativeCommandError::function_not_found);
            return invoke(n,rest,ctx,depth);
        }
        if(!n.handler&&!n.alias)return NativeCommandResult::failure(NativeCommandError::function_not_found);
        return invoke(n,args,ctx,depth);
    }
    [[nodiscard]] NativeCommandResult invoke(const Node& n,std::span<NativeLazyArgument> args,
        NativeCommandContext& ctx,std::size_t depth)const{
        if(n.right.empty()||!ctx.authorize||!ctx.authorize(n.right))
            return NativeCommandResult::failure(NativeCommandError::missing_rights);
        if(n.handler)return n.handler(ctx,args);
        if(!n.alias)return NativeCommandResult::failure(NativeCommandError::function_not_found);
        struct Restore{
            NativeCommandContext& ctx;std::span<NativeLazyArgument> prior;bool active;
            ~Restore(){ctx.alias_arguments=prior;ctx.alias_active=active;}
        } restore{ctx,ctx.alias_arguments,ctx.alias_active};
        ctx.alias_arguments=args;ctx.alias_active=true;
        return evaluate(*n.alias,n.alias->root,ctx,depth+1,false);
    }
};
} // namespace mssv
