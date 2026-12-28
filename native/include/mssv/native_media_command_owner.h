// Licensed under OSL-3.0. Media commands submit actual resolver jobs;
// the service routes completions to the serialized current bot owner.
// Success of command dispatch means accepted for processing, not played.
#pragma once
#include "mssv/native_resolver_jobs.h"
#include "mssv/native_library_commands.h"
#include <chrono>
namespace mssv {
template<class Jobs=NativeResolverJobs<>>
class NativeMediaCommandOwner {
public:
    using Clock=typename Jobs::Clock;
    using Result=typename Jobs::Result;
    using M=NativePlayManager;
    enum class Action {play,enqueue,list_add,list_insert,list_import,resolve_current};
    enum class Completion {applied,stale,denied,resolve_failed,storage_failed,cleanup_failed,invalid};
    // Revalidate the authenticated principal's current authority before
    // an asynchronous side effect. Route lifetime is checked separately.
    using Origin=NativeCommandContext::Origin;
    using Reauthorize=std::function<bool(const NativeInvokerData&,Origin,std::u16string_view)>;
    using Admit=std::function<bool(std::u16string_view)>;
private:
    struct Pending {
        std::uint64_t token=0,play_ticket=0,store_revision=0;
        Action action;
        NativeInvokerData actor;
        ResourceText right;
        std::string list;
        std::optional<std::uint32_t> index;
        std::optional<NativePlayInfo> info;
        Origin origin=Origin::unspecified;
    };
    Jobs& jobs_;
    NativePlayManager& play_;
    NativePlaylistStore& store_;
    const std::uint64_t route_;
    Admit admit_;
    Reauthorize authorize_;
    std::function<bool()> resume_;
    std::optional<Pending> pending_;
    bool retired_=false;
    static bool list_action(Action a)noexcept{
        return a==Action::list_add||a==Action::list_insert||a==Action::list_import;
    }
public:
    NativeMediaCommandOwner(Jobs& jobs,M& play,NativePlaylistStore& store,std::uint64_t route,
        Admit admit,Reauthorize authorize,std::function<bool()> resume={}):jobs_(jobs),play_(play),store_(store),route_(route),
        admit_(std::move(admit)),authorize_(std::move(authorize)),resume_(std::move(resume)){}
    NativeMediaCommandOwner(const NativeMediaCommandOwner&)=delete;
    NativeMediaCommandOwner& operator=(const NativeMediaCommandOwner&)=delete;
    ~NativeMediaCommandOwner(){retire();}
    void retire(){
        retired_=true;
        if(pending_)(void)jobs_.cancel(pending_->token,route_);
        pending_.reset();
    }
    [[nodiscard]] bool busy()const noexcept{return pending_.has_value();}
    // A stop/next/replacement invalidates queued playback jobs immediately,
    // without waiting for a slow provider. The service still collects their
    // old completion and any scratch retirement diagnostic.
    void synchronize(){
        if(pending_&&!list_action(pending_->action)&&play_.ticket()!=pending_->play_ticket){
            (void)jobs_.cancel(pending_->token,route_);pending_.reset();
        }
    }
    [[nodiscard]] bool resume_or_current(const NativeInvokerData& actor,Origin origin){
        synchronize();
        if(retired_||pending_||!authorize_||origin==Origin::unspecified||
            !actor.client_uid.valid()||!authorize_(actor,origin,u"cmd.play"))return false;
        if(play_.playing())return resume_&&resume_();
        return play_.move(actor,PlaylistMove::current)==M::Outcome::accepted;
    }
    // Completion notification carries the original principal and command
    // origin. The application must still validate its current transport
    // session before delivering a reply; UID alone is not a session ID.
    struct Report {
        std::uint64_t token=0,route=0;
        Completion status=Completion::stale;
        std::optional<NativeInvokerData> actor;
        Origin origin=Origin::unspecified;
        ResourceText right;
    };
    [[nodiscard]] Report apply_report(Result result){
        Report report;report.token=result.token;report.route=result.route;
        if(pending_&&result.route==route_&&result.token==pending_->token){
            report.actor=pending_->actor;report.origin=pending_->origin;report.right=pending_->right;
        }
        report.status=apply(std::move(result));return report;
    }
    [[nodiscard]] std::optional<std::uint64_t> submit(Action action,const NativeInvokerData& actor,Origin origin,
        ResourceText right,ResourceText link,std::string list={},std::optional<std::uint32_t> index={},
        std::optional<ResourceText> type={},std::optional<NativePlayInfo> info={}){
        synchronize();
        if(retired_||!route_||!admit_||!authorize_||pending_||action==Action::resolve_current||origin==Origin::unspecified||
            !actor.client_uid.valid()||!authorize_(actor,origin,right)||link.empty())return {};
        const bool durable=list_action(action);
        auto revision=store_.revision();
        if(durable&&(!revision||!native_config_io_detail::name_ok(list)))return {};
        if(durable&&action!=Action::list_import){
            auto existing=store_.read(list);
            if(!existing.list||(action==Action::list_insert&&(!index||*index>=existing.list->size())))return {};
        }
        typename Jobs::Request req;
        req.route=route_;req.kind=action==Action::list_import?Jobs::Kind::playlist:Jobs::Kind::link;
        req.link=std::move(link);req.type=std::move(type);req.admit=admit_;
        req.deadline=Clock::now()+std::chrono::seconds(30);
        req.metadata_only=durable;
        Pending next{0,play_.ticket(),revision.value_or(0),action,actor,std::move(right),std::move(list),index,std::move(info),origin};
        auto token=jobs_.submit(std::move(req));if(!token)return {};
        next.token=*token;pending_=std::move(next);return token;
    }
    // Dispatch by-id work for a queued item without blocking the reactor.
    // Its authority is the current admitted manager ticket, not user text.
    [[nodiscard]] bool pump(){
        synchronize();
        if(retired_||pending_||!admit_||!route_||!play_.request())return false;
        auto request=*play_.request();
        typename Jobs::Request req;req.route=route_;req.kind=Jobs::Kind::by_id;
        req.resource=request.item.resource;req.admit=admit_;
        req.deadline=Clock::now()+std::chrono::seconds(30);
        auto token=jobs_.submit(std::move(req));if(!token)return false;
        pending_=Pending{*token,request.ticket,0,Action::resolve_current,request.invoker,{},{},{},{}};
        return true;
    }
    [[nodiscard]] Completion apply(Result result){
        if(result.cleanup_failed&&(!pending_||result.token!=pending_->token||result.route!=route_))return Completion::cleanup_failed;
        if(retired_||result.route!=route_||!pending_||result.token!=pending_->token)return Completion::stale;
        auto p=std::move(*pending_);pending_.reset();
        if(result.cleanup_failed)return Completion::cleanup_failed;
        if(!list_action(p.action)&&play_.ticket()!=p.play_ticket)return Completion::stale;
        if(p.action!=Action::resolve_current&&(!authorize_||!authorize_(p.actor,p.origin,p.right)))return Completion::denied;
        if(!result.ok()){
            if(p.action==Action::resolve_current)(void)play_.failed(p.play_ticket,false);
            return Completion::resolve_failed;
        }
        if(list_action(p.action)){
            if(store_.revision()!=p.store_revision)return Completion::stale;
            NativeConfigIo status=NativeConfigIo::invalid;
            if(p.action==Action::list_import&&result.playlist)
                status=store_.import(p.store_revision,p.list,*result.playlist);
            else if(result.play){
                NativePlaylistItem item{std::move(result.play->resource),{}};
                status=store_.edit(p.list,[&](NativePlaylist& list){
                    auto edit=p.action==Action::list_insert&&p.index?
                        list.insert(*p.index,std::move(item)):list.add(std::move(item));
                    return edit==PlaylistEdit::ok?NativeConfigIo::ok:NativeConfigIo::invalid;
                });
            }
            return status==NativeConfigIo::ok?Completion::applied:Completion::storage_failed;
        }
        if(!result.play||result.play->temporary_file)return Completion::invalid;
        auto& resource=*result.play;
        if(p.action==Action::resolve_current){
            if(!play_.request()||!(play_.request()->item.resource==resource.resource)){
                (void)play_.failed(p.play_ticket,false);return Completion::invalid;
            }
            auto status=play_.resolved(p.play_ticket,resource);
            if(status==M::Outcome::invalid)(void)play_.failed(p.play_ticket,false);
            return status==M::Outcome::accepted?Completion::applied:Completion::invalid;
        }
        resource.play_info=merge_play_info(p.info,resource.play_info);
        NativePlaylistItem item=NativePlaylistItem::from(resource);
        auto status=p.action==Action::play?play_.play_items(p.actor,std::span(&item,1)):
            play_.enqueue(p.actor,std::span(&item,1));
        if(status!=M::Outcome::accepted)return Completion::invalid;
        // The current resolve request is for this exact canonical resource.
        // Reuse the already resolved source rather than resolving twice.
        if(play_.ticket()!=p.play_ticket&&play_.request()&&play_.request()->item.resource==resource.resource){
            auto ticket=play_.ticket();
            if(play_.resolved(ticket,resource)!=M::Outcome::accepted){
                (void)play_.failed(ticket,false);return Completion::invalid;
            }
        }
        return Completion::applied;
    }
};
template<class Jobs>
bool native_register_media_commands(NativeCommandDispatcher& d,NativeMediaCommandOwner<Jobs>& owner){
    using namespace library_command_detail;
    using A=typename NativeMediaCommandOwner<Jobs>::Action;
    for(auto path:{u"play",u"yt",u"add",u"list add",u"list insert",u"list import",u"list from"}){
        if(!d.register_handler(path,[&owner,path=std::u16string_view(path)](auto& ctx,Args a)->R{
            auto who=invoker(ctx);if(!who)return fail(E::missing_context);
            if(path==u"play"&&a.empty())return owner.resume_or_current(*who,ctx.origin)?R{}:fail();
            A action=A::play;std::string list;std::optional<ResourceText> type;
            std::optional<std::uint32_t> index;std::optional<NativePlayInfo> info;
            std::size_t link_at=0;
            if(path==u"add")action=A::enqueue;
            if(path.starts_with(u"list ")){
                action=path==u"list add"?A::list_add:path==u"list insert"?A::list_insert:A::list_import;
                auto expected=path==u"list insert"||path==u"list from"?3u:2u;
                if(a.size()!=expected)return fail(E::missing_parameter);
                auto name=id(a[path==u"list from"?1:0]);if(!name)return fail();list=std::move(*name);
                if(path==u"list from"){type=str(a[0]);if(!type)return fail();}
                if(path==u"list insert"){index=number<std::uint32_t>(a[1]);if(!index)return fail();}
                link_at=a.size()-1;
            }else{
                if(a.empty()||a.size()>2)return fail(E::missing_parameter);
                if(a.size()==2){
                    auto attr=str(a[1]);if(!attr||!attr->starts_with(u"@"))return fail();
                    auto utf=native_utf16_to_utf8(std::u16string_view(*attr).substr(1));
                    auto offset=utf?native_parse_time(*utf):std::nullopt;
                    if(!offset||offset->count()<0)return fail();
                    info.emplace();info->start_offset=*offset;
                }
            }
            auto link=str(a[link_at]);if(!link)return fail();
            ResourceText right=u"cmd.";for(auto c:path)right+=c==u' '?u'.':c;
            auto token=owner.submit(action,*who,ctx.origin,std::move(right),std::move(*link),std::move(list),index,std::move(type),std::move(info));
            if(!token)return fail();
            // The token is not a playback-success response. The runtime
            // owner must deliver the later completion to the same caller.
            auto display=native_utf8_to_utf16("Accepted resolver job "+std::to_string(*token));
            return result(NativeJson{NativeJson::Object{{"Accepted",NativeJson{true}},{"Job",NativeJson{*token}}}},std::move(*display));
        }))return false;
    }
    return true;
}
}
