// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_PLAYBACK_BINDINGS_H
#define MSSV_TS_PLAYBACK_BINDINGS_H
#include "mssv/ts_playback_voice_sink.h"

namespace mssv::ts {
// Serialized owner registry for channel-audio attachments on one shared
// reactor. A connection slot owns at most one sink, with immutable handle,
// epoch and attempt. Players, guards, set and reactor are borrowed and must
// outlive the registry or their explicit detach. No new threads, allocation
// or network I/O. Owner must drain admitted commands, handle lifecycle and
// close the matching transport on revocation BEFORE polling again (detach
// alone cannot remove a transport-staged datagram). Owner stops decoders.
template<class PollSet,class Reactor,std::size_t Capacity=Reactor::capacity>
class PlaybackBindings final {
    static_assert(Capacity>0&&Capacity<=Reactor::capacity);
public:
    using Time=typename PollSet::Time;
    using Token=typename Reactor::Token;
    using Sink=PlaybackVoiceSink<PollSet>;
    PlaybackBindings(PollSet& set,Reactor& reactor) noexcept:set_(set),reactor_(reactor){}
    PlaybackBindings(const PlaybackBindings&)=delete;
    PlaybackBindings& operator=(const PlaybackBindings&)=delete;
    ~PlaybackBindings(){
        for(auto& slot:slots_)if(slot.token)(void)reactor_.detach(*slot.token);
    }

    template<class Player>
    [[nodiscard]] std::optional<Token> attach(ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,Time now,Player& player,VoiceCodec codec,
        const ChannelPlaybackGuard& guard,std::uint64_t position_ns=0) noexcept
    {
        if(!guard.permits(epoch))return std::nullopt;
        return attach_impl(handle,epoch,attempt,now,player,codec,&guard,position_ns);
    }
    // Existing ungated CLI behavior, explicitly distinct from dedicated
    // channel testing. Never use as a fallback for failed authorization.
    template<class Player>
    [[nodiscard]] std::optional<Token> attach_compatibility(ConnectionPollHandle handle,
        std::uint64_t epoch,std::uint64_t attempt,Time now,Player& player,VoiceCodec codec) noexcept
    {return attach_impl(handle,epoch,attempt,now,player,codec,nullptr);}

    [[nodiscard]] bool notify_after_send(const ConnectionPollItem& item,
        const ConnectionDispatch& dispatch) noexcept
    {
        if(item.handle.slot>=Capacity)return false;
        auto& slot=slots_[item.handle.slot];
        return slot.token&&slot.handle==item.handle&&slot.sink&&
            slot.sink->notify_after_send(reactor_,*slot.token,item,dispatch);
    }
    // Snapshot each registered transport once before ticking any player.
    // A bot with admitted commands, an unavailable/leased transport or a
    // revoked guard cannot stage media; other bots retain their deadlines.
    // A mismatched epoch/attempt is never a reason to rebind a sink.
    // Owner still handles failures, closes revoked transports and discards
    // attachments BEFORE polling again. This is a staging gate only.
    [[nodiscard]] bool run_ready(std::uint64_t now_ns,Time now) noexcept
    {
        std::array<std::optional<Token>,Reactor::capacity> eligible{};
        for(const auto& slot:slots_){
            if(!slot.token)continue;
            const auto plan=set_.snapshot(slot.handle,now);
            if(!plan||plan->epoch!=slot.epoch||plan->phase!=ReconnectPhase::connected||
                plan->recover||plan->report_failure||plan->confirm||!plan->transport||
                plan->transport->attempt!=slot.attempt||
                plan->transport->phase!=OwnedConnectionPhase::connected||
                plan->transport->needs_work||
                (slot.guard&&(!slot.guard->permits(slot.epoch)||
                    plan->transport->normal_command||plan->transport->low_command)))continue;
            if(slot.token->slot<eligible.size())eligible[slot.token->slot]=slot.token;
        }
        return reactor_.run_ready_if(now_ns,[&](Token token) noexcept {
            return token.slot<eligible.size()&&eligible[token.slot]&&*eligible[token.slot]==token;
        });
    }

    [[nodiscard]] bool detach(ConnectionPollHandle handle,Token token) noexcept
    {return remove(handle,token,{});}

    // Retire one track while keeping its transport available. This also
    // removes any voice packet already staged on the socket's send lane.
    [[nodiscard]] bool retire(ConnectionPollHandle handle,Token token,Time now) noexcept
    {return remove(handle,token,now);}
private:
    [[nodiscard]] bool remove(ConnectionPollHandle handle,Token token,std::optional<Time> retire_at) noexcept
    {
        if(handle.slot>=Capacity)return false;
        auto& slot=slots_[handle.slot];
        if(!slot.token||slot.handle!=handle||*slot.token!=token)return false;
        if(retire_at){
            if(!slot.sink||!slot.sink->retire_track(reactor_,token,*retire_at))return false;
        }else if(!reactor_.detach(token))return false;
        slot.token.reset();slot.sink.reset();slot.handle={};
        slot.epoch=0;slot.attempt=0;slot.guard=nullptr;return true;
    }
    struct Slot {
        ConnectionPollHandle handle{};
        std::uint64_t epoch=0,attempt=0;
        const ChannelPlaybackGuard* guard=nullptr;
        std::optional<Sink> sink;
        std::optional<Token> token;
    };
    template<class Player>
    [[nodiscard]] std::optional<Token> attach_impl(ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,Time now,Player& player,VoiceCodec codec,
        const ChannelPlaybackGuard* guard,std::uint64_t position_ns=0) noexcept
    {
        if(handle.slot>=Capacity||!handle.generation||!epoch||!attempt)return std::nullopt;
        auto& slot=slots_[handle.slot];
        if(slot.token||slot.sink)return std::nullopt;
        const auto plan=set_.snapshot(handle,now);
        if(!plan||plan->epoch!=epoch||plan->phase!=ReconnectPhase::connected||
            !plan->transport||plan->transport->attempt!=attempt||
            plan->transport->phase!=OwnedConnectionPhase::connected||
            (guard&&(plan->transport->normal_command||plan->transport->low_command)))return std::nullopt;
        if(guard)slot.sink.emplace(set_,handle,epoch,attempt,codec,*guard);
        else slot.sink.emplace(set_,handle,epoch,attempt,codec);
        std::optional<Token> token;
        if(!position_ns)token=reactor_.attach(player,*slot.sink);
        else if constexpr(requires{reactor_.attach(player,*slot.sink,position_ns);})
            token=reactor_.attach(player,*slot.sink,position_ns);
        if(!token){slot.sink.reset();return std::nullopt;}
        slot.handle=handle;slot.epoch=epoch;slot.attempt=attempt;slot.guard=guard;
        slot.token=token;return token;
    }
    PollSet& set_;
    Reactor& reactor_;
    std::array<Slot,Capacity> slots_{};
};
} // namespace mssv::ts
#endif
