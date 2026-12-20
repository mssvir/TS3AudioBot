// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_LIFECYCLE_H
#define MSSV_NATIVE_BOT_LIFECYCLE_H

#include "mssv/native_bot_registry.h"
#include "mssv/ts_guarded_playback_owner.h"

namespace mssv::ts {

// Owner-thread lifetime of the transports, their identities and media.
// The service supplies trusted launch parameters and drives poll results.
// A leased connection cannot be disconnected or erased until the owner
// collects the worker completion. A failed cleanup retains the registration.
template<class Queue,class Reactor,std::size_t Capacity>
class NativeBotLifecycle final {
public:
    using PollSet=typename Queue::PollSet;
    using Time=typename PollSet::Time;
    using Bot=typename PollSet::Bot;
    using Owner=GuardedPlaybackOwner<Queue,Reactor>;
    using Registry=NativeBotRegistry<PollSet,Capacity>;
    enum class Stop { stopped,missing,busy,cleanup_failed };
    using RetryLaunch=std::optional<ReconnectLaunch>(*)(void*,BotRegistration,Time);

    [[nodiscard]] PollSet& connections() noexcept {return connections_;}
    [[nodiscard]] Queue& queue() noexcept {return queue_;}
    [[nodiscard]] Reactor& reactor() noexcept {return reactor_;}
    [[nodiscard]] typename Owner::Bindings& bindings() noexcept {return bindings_;}
    [[nodiscard]] const Registry& registry() const noexcept {return registry_;}

    [[nodiscard]] std::optional<BotRegistration> create(std::unique_ptr<Identity> identity,
        const PublicPoint& pin,const ReconnectConfig& reconnect,std::uint64_t channel,
        std::string_view name,std::string_view display_server,Time now,bool keepalive=true)
    {
        ClientUid uid{};
        if(registry_.closing()||registry_.size()==Capacity||!identity||!channel||
            !identity->uid(uid))return {};
        auto slot=std::make_unique<Slot>(std::move(identity),pin,reconnect,keepalive);
        const auto bot=registry_.attach(slot->transport,name,display_server,now);
        if(!bot)return {};
        slot->playback.emplace(connections_,bindings_,slot->media,*registry_.transport(*bot),
            channel,std::string_view(uid.data(),uid.size()));
        slots_[bot->id]=std::move(slot);
        return bot;
    }

    [[nodiscard]] Owner* playback(BotRegistration bot) noexcept
    {
        if(registry_.by_id(bot.id)!=bot)return nullptr;
        return &*slots_[bot.id]->playback;
    }

    [[nodiscard]] bool connect(BotRegistration bot,Time now,const ReconnectLaunch& launch) noexcept
    {
        auto* owner=playback(bot);
        if(!owner||registry_.closing()||!owner->cleanup_media()||
            !registry_.start(bot,now,launch))return false;
        if(owner->adopt(now))return true;
        const auto handle=*registry_.transport(bot);
        if(const auto plan=connections_.snapshot(handle,now))
            (void)connections_.stop(handle,plan->epoch);
        return false;
    }

    [[nodiscard]] bool retry(BotRegistration bot,std::uint64_t old_epoch,Time now,
        const ReconnectLaunch& launch) noexcept
    {
        auto* owner=playback(bot);
        return owner&&!registry_.closing()&&owner->retry(old_epoch,now,launch);
    }

    [[nodiscard]] Stop disconnect(BotRegistration bot,Time now) noexcept
    {
        const auto handle=registry_.transport(bot);
        if(!handle)return Stop::missing;
        const auto plan=connections_.snapshot(*handle,now);
        if(!plan)return Stop::busy;
        auto& owner=*playback(bot);
        if(plan->phase==ReconnectPhase::attempt||plan->phase==ReconnectPhase::connected){
            if(owner.stop(plan->epoch,now)!=Owner::Retire::retired)return Stop::cleanup_failed;
        }else if(plan->phase==ReconnectPhase::waiting&&!connections_.stop(*handle,plan->epoch)){
            return Stop::cleanup_failed;
        }
        // Explicit disconnect cancels any in-flight request after closing
        // the socket. Retry handling may instead consume it separately.
        (void)connections_.recover(*handle,plan->epoch);
        return owner.cleanup_media()?Stop::stopped:Stop::cleanup_failed;
    }

    [[nodiscard]] Stop erase(BotRegistration bot,Time now) noexcept
    {
        const auto status=disconnect(bot,now);
        if(status!=Stop::stopped)return status;
        if(!registry_.release(bot,now,true))return Stop::cleanup_failed;
        slots_[bot.id].reset();
        return Stop::stopped;
    }

    // Apply the owner policy before processing HTTP or starting another
    // poll. An optional provider supplies trusted data only for a due retry.
    // Its views need to survive until retry() returns and must not reenter.
    [[nodiscard]] bool drive(const typename Queue::Iteration& round,
        RetryLaunch prepare_retry=nullptr,void* context=nullptr)
    {
        if(round.error||round.polled.control_events||!round.completed.wake_ok)return false;
        using H=OwnedHandshakeStep;
        for(std::size_t i=0;i<round.completed.count;++i){
            const auto& completion=round.completed.items[i];
            if(!completion.released||completion.state!=WorkerCompletionState::finished||!completion.step)
                return false;
            if(*completion.step==H::failed||*completion.step==H::invalid){
                if(!retire(completion.handle,completion.epoch,Time::clock::now()))return false;
            }
        }
        for(std::size_t i=0;i<round.count;++i)
            if(!dispatch(round.polled.items[i],round.dispatched[i],prepare_retry,context))return false;

        const auto now=Time::clock::now();
        for(std::size_t id=0;id<Capacity;++id){
            const auto bot=registry_.by_id(id);
            if(!bot)continue;
            auto& owner=*playback(*bot);
            if(owner.pending()||owner.guard().state()!=ChannelPlaybackState::awaiting_snapshot)continue;
            std::array<char,normal_outgoing_limit> command{};
            switch(owner.request(now,command)){
            case TrackedSendStatus::staged:
            case TrackedSendStatus::busy:
            case TrackedSendStatus::not_ready:break;
            default:
                if(disconnect(*bot,now)!=Stop::stopped)return false;
            }
        }
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        return bindings_.run_ready(static_cast<std::uint64_t>(ns),now);
    }

    [[nodiscard]] bool shutdown()
    {
        registry_.close_admission();
        queue_.shutdown();
        const auto completed=queue_.collect();
        bool clean=completed.wake_ok&&queue_.outstanding()==0;
        for(std::size_t i=0;i<completed.count;++i)clean=completed.items[i].released&&clean;
        for(std::size_t id=0;id<Capacity;++id)
            if(const auto bot=registry_.by_id(id))
                clean=(erase(*bot,Time::clock::now())==Stop::stopped)&&clean;
        return clean;
    }

private:
    [[nodiscard]] std::optional<BotRegistration> registration(ConnectionPollHandle handle) const noexcept
    {
        for(std::size_t id=0;id<Capacity;++id)
            if(const auto bot=registry_.by_id(id);bot&&registry_.transport(*bot)==handle)return bot;
        return {};
    }

    [[nodiscard]] bool retire(ConnectionPollHandle handle,std::uint64_t epoch,Time now) noexcept
    {
        const auto bot=registration(handle);
        const auto plan=connections_.snapshot(handle,now);
        // A terminal result from an old epoch cannot close a fresh socket.
        return !bot||!plan||plan->epoch!=epoch||disconnect(*bot,now)==Stop::stopped;
    }

    [[nodiscard]] typename Queue::CommandDrain drain(Owner& owner,const ConnectionPollItem& item)
    {
        // Allocated once for the owner, only when a command arrives.
        if(!commands_)commands_=std::make_unique<CommandBuffers>();
        return owner.drain(queue_,item,8,commands_->assembled,commands_->text);
    }

    [[nodiscard]] bool dispatch(const ConnectionPollItem& item,const typename Queue::Dispatch& event,
        RetryLaunch prepare_retry,void* context)
    {
        using K=ConnectionDispatchKind;
        using H=OwnedHandshakeStep;
        using D=typename Queue::DrainStatus;
        const auto now=Time::clock::now();
        const auto bot=registration(item.handle);
        if(!bot)return true;
        auto& owner=*playback(*bot);
        const auto abort_attempt=[&]{return retire(item.handle,item.plan.epoch,now);};
        switch(event.connection.kind){
        case K::idle:
        case K::stale:return true;
        case K::work:return event.admission!=Queue::WorkAdmission::invalid_budget;
        case K::invalid:return false;
        case K::recover:(void)connections_.recover(item.handle,item.plan.epoch);return true;
        case K::transport_error:
        case K::report_failure:return abort_attempt();
        case K::confirm:return !connections_.current(item,now)||owner.confirm(item,now)||abort_attempt();
        case K::command:{
            const auto result=drain(owner,item);
            // A refused application message can revoke channel proof.
            if(result.status==D::stopped||result.status==D::invalid||result.status==D::failed)
                return retire(item.handle,item.plan.epoch,Time::clock::now());
            return true;
        }
        case K::io:{
            const auto& result=event.connection.io;
            if(!result)return false;
            if(result->step==H::failed||result->step==H::invalid)return abort_attempt();
            (void)bindings_.notify_after_send(item,event.connection);
            return true;
        }
        case K::retry:{
            if(!connections_.current(item,now))return true;
            if(prepare_retry)
                if(const auto launch=prepare_retry(context,*bot,now))
                    return retry(*bot,item.plan.epoch,now,*launch)||abort_attempt();
            return abort_attempt();
        }
        }
        return false;
    }

    struct CommandBuffers {
        std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
        std::array<std::uint8_t,command_text_limit> text{};
    };

    struct Slot {
        Slot(std::unique_ptr<Identity> key,const PublicPoint& pin,const ReconnectConfig& reconnect,
            bool keepalive)
            :identity(std::move(key)),connection(*identity,pin,response,keepalive),transport(connection,reconnect){}

        std::unique_ptr<Identity> identity;
        std::array<char,normal_outgoing_limit> response{};
        typename Bot::Connection connection;
        Bot transport;
        NativePlaybackSession media{2,64000};
        std::optional<Owner> playback;
    };

    PollSet connections_{};
    Reactor reactor_{};
    Registry registry_{connections_};
    typename Owner::Bindings bindings_{connections_,reactor_};
    std::array<std::unique_ptr<Slot>,Capacity> slots_{};
    std::unique_ptr<CommandBuffers> commands_;
    // On exception/destruction, join the workers before destroying their
    // borrowed transport and identity storage.
    Queue queue_{connections_};
};
} // namespace mssv::ts
#endif
