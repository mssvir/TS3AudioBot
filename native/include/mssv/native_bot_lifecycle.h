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
    // On exception/destruction, join the workers before destroying their
    // borrowed transport and identity storage.
    Queue queue_{connections_};
};
} // namespace mssv::ts
#endif
