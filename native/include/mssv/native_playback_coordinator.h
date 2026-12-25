// Licensed under OSL-3.0. Serialized native playback lifecycle composition.
// External resolver/decoder workers own all rejected or temporary resources.
// No thread, network request, new transport, or implicit decoder startup.
#pragma once
#include "mssv/native_play_manager.h"
#include "mssv/native_graph_player.h"
#include "mssv/native_history_store.h"
namespace mssv {
class NativePlaybackCoordinator {
public:
    using M=NativePlayManager;
    using Ticket=M::Ticket;
    using Outcome=M::Outcome;
    using Source=NativeGraphPlayer::Source;
    struct Start {
        Ticket play,graph;
        bool operator==(const Start&)const noexcept=default;
    };
    struct Publication {
        Outcome outcome=Outcome::invalid;
        bool published=false;
        std::optional<NativeConfigIo> history_status;
    };
private:
    M& manager_;
    NativeGraphPlayer& graph_;
    NativeHistoryStore* history_;
    bool fill_deleted_;
    std::optional<Start> pending_;
    bool current(Start s)const noexcept{
        return pending_==s&&manager_.ticket()==s.play&&manager_.phase()==M::Phase::starting;
    }
public:
    NativePlaybackCoordinator(M& manager,NativeGraphPlayer& graph,NativeHistoryStore* history=nullptr,
        bool fill_deleted=false):manager_(manager),graph_(graph),history_(history),fill_deleted_(fill_deleted){}
    NativePlaybackCoordinator(const NativePlaybackCoordinator&)=delete;
    NativePlaybackCoordinator& operator=(const NativePlaybackCoordinator&)=delete;
    // Resolution and the BeforeResourceStarted hook already completed on
    // the owner. Capture both tickets before launching an external worker.
    [[nodiscard]] std::optional<Start> begin(Ticket ticket,std::uint64_t now){
        if(manager_.ticket()!=ticket||manager_.phase()!=M::Phase::before_start||!manager_.candidate())return {};
        // Temporary file custody needs a real external cleanup owner.
        if(manager_.candidate()->play_resource.temporary_file)return {};
        auto graph=graph_.begin_start(now);if(!graph)return {};
        if(manager_.before_completed(ticket)!=Outcome::accepted){
            (void)graph_.fail_start(graph,now);return {};
        }
        pending_=Start{ticket,graph};return pending_;
    }
    // A stale completion is returned intact to its owning worker. On a
    // successful publication history is attempted exactly once, never
    // automatically retried after uncertain persistence.
    [[nodiscard]] Publication complete(Start start,std::unique_ptr<Source>& source,std::uint64_t now,std::int64_t utc){
        if(!current(start))return {Outcome::stale,false,{}};
        if(!source)return {Outcome::invalid,false,{}};
        if(!graph_.complete_start(start.graph,source,now)){
            (void)graph_.fail_start(start.graph,now);pending_.reset();
            return {manager_.failed(start.play,!graph_.attachment()),false,{}};
        }
        pending_.reset();
        if(manager_.start_completed(start.play,graph_.attachment())!=Outcome::accepted){
            auto stopped=graph_.stop(now);(void)manager_.stop(stopped);
            return {Outcome::invalid,false,{}};
        }
        Publication result{Outcome::accepted,true,{}};
        if(history_){
            const auto* playing=manager_.current();
            if(playing&&playing->play_info()){
                try{
                    result.history_status=history_->log({playing->resource_data(),playing->play_info()->resource_owner_uid},
                        utc,fill_deleted_).status;
                }catch(...){result.history_status=NativeConfigIo::io_error;}
            }
        }
        return result;
    }
    [[nodiscard]] Outcome failed(Start start,std::uint64_t now){
        if(!current(start))return Outcome::stale;
        if(!graph_.fail_start(start.graph,now))return Outcome::invalid;
        pending_.reset();return manager_.failed(start.play,false);
    }
    // The AfterResourceStarted hook belongs to the owner and can be async.
    [[nodiscard]] Outcome after(Ticket ticket){return manager_.after_completed(ticket);}
    // Consume graph notifications after graph tick returns. EOF during an
    // after hook is deferred by the manager until the owner completes it.
    // Return a ticket for ResourceStopped; the owner then calls end_hook.
    [[nodiscard]] std::optional<Ticket> events(std::uint64_t now){
        if(auto event=graph_.take_event()){
            if(event->type==NativeGraphPlayer::Event::Type::end)(void)manager_.natural_end(event->attachment);
            else (void)manager_.update(event->attachment,event->info);
        }
        if(!manager_.take_end())return {};
        if(!graph_.stop(now)){(void)manager_.stop(false);return {};}
        return manager_.ticket();
    }
    [[nodiscard]] Outcome end_hook(Ticket ticket){return manager_.end_hook_completed(ticket);}
    [[nodiscard]] Outcome stop(std::uint64_t now){
        pending_.reset();return manager_.stop(graph_.stop(now));
    }
};
// The stop command now retires graph and logical state through one owner,
// rather than just clearing a queue or reporting a synthetic success.
inline bool native_register_playback_stop(NativeCommandDispatcher& dispatcher,NativePlaybackCoordinator& owner,
    std::function<std::uint64_t()> now){
    if(!now)return false;
    return dispatcher.register_handler(u"stop",[&owner,now=std::move(now)](auto&,std::span<NativeLazyArgument> args){
        using R=NativeCommandResult;using E=NativeCommandError;
        if(!args.empty())return R::failure(E::command_error);
        return owner.stop(now())==NativePlayManager::Outcome::accepted?R{}:R::failure(E::command_error);
    });
}
}
