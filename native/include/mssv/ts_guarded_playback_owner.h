// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_GUARDED_PLAYBACK_OWNER_H
#define MSSV_TS_GUARDED_PLAYBACK_OWNER_H
#include "mssv/ts_playback_bindings.h"
#include "mssv/ts_playback_probe.h"
#include "mssv/ts_connection_work_queue.h"

namespace mssv::ts {
// One guarded bot's owner state on the common poll set and reactor.
// No implicit retry, endpoint resolution, credentials or allocation here.
// The caller owns the shared queue, dispatch loop, player and
// trusted launch parameters, handles all errors before another poll, and
// must explicitly retire before destruction. Borrowed objects outlive it.
// Detached decoder start and stop run on the caller's shared worker queue.
template<class Queue,class Reactor>
class GuardedPlaybackOwner final {
public:
    using PollSet=typename Queue::PollSet;
    using Bindings=PlaybackBindings<PollSet,Reactor>;
    using Time=typename PollSet::Time;
    using Token=typename Reactor::Token;
    using Drain=typename Queue::CommandDrain;
    using ApplicationObserver=void(*)(void*,Type,std::uint16_t,const CommandSessionMessage&,std::string_view) noexcept;
    enum class Start {started,pending,not_ready,decoder_failed,attach_failed};
    enum class Retire {retired,stale,transport_failed,cleanup_failed};

    GuardedPlaybackOwner(PollSet& set,Bindings& bindings,NativePlaybackSession& media,
        ConnectionPollHandle handle,std::uint64_t channel,std::string_view uid) noexcept
        :set_(set),bindings_(bindings),media_(media),handle_(handle),channel_(channel),
         configured_(channel!=0&&uid.size()==uid_.size())
    {if(configured_)std::copy(uid.begin(),uid.end(),uid_.begin());}
    GuardedPlaybackOwner(const GuardedPlaybackOwner&)=delete;
    GuardedPlaybackOwner& operator=(const GuardedPlaybackOwner&)=delete;
    ~GuardedPlaybackOwner(){
        if(active_)(void)probe_.close(handle_,epoch_,attempt_);
        if(token_)(void)bindings_.detach(handle_,*token_);
    }

    // Adopt a fresh, registered transport only before session confirmation.
    [[nodiscard]] bool adopt(Time now) noexcept
    {
        if(!configured_||active_||cleanup_pending_||token_)return false;
        const auto p=set_.snapshot(handle_,now);
        if(!p||p->phase!=ReconnectPhase::attempt||!p->transport||
            p->recover||p->report_failure||p->confirm||
            p->transport->phase!=OwnedConnectionPhase::bootstrap||
            !probe_.begin_attempt(handle_,p->epoch,p->transport->attempt,channel_,
                {uid_.data(),uid_.size()}))return false;
        epoch_=p->epoch;attempt_=p->transport->attempt;active_=true;return true;
    }
    [[nodiscard]] std::optional<Token> token() const noexcept {return token_;}
    // Only the published attachment owns the PCM pipeline on this thread.
    // The decoder startup/cleanup worker must never race a gain change.
    [[nodiscard]] std::optional<unsigned> human_volume(Token token) const noexcept
    {
        if(!active_||retiring_media_||!token_||*token_!=token||!guard().permits(epoch_))return {};
        return human_volume_;
    }
    [[nodiscard]] bool set_human_volume(Token token,unsigned level) noexcept
    {
        if(level>100||!human_volume(token)||!media_.set_human_volume(static_cast<float>(level)))return false;
        human_volume_=level;
        return true;
    }
    // Borrow only for the current published attachment, on the serialized
    // owner thread. Never access media during worker startup or cleanup.
    [[nodiscard]] NativePlaybackSession* icy_player(Token token) noexcept
    {
        if(!active_||retiring_media_||!token_||*token_!=token||!guard().permits(epoch_))return nullptr;
        return &media_;
    }
    // HLS uses the same generation-bound publication guard as ICY.
    // The returned pointer is borrowed for this owner turn only.
    [[nodiscard]] NativePlaybackSession* hls_player(Token token) noexcept
    {
        auto* player=icy_player(token);
        return player&&player->hls_input_active()?player:nullptr;
    }
    [[nodiscard]] const ChannelPlaybackGuard& guard() const noexcept {return probe_.guard();}
    [[nodiscard]] bool pending() const noexcept {return probe_.pending();}
    [[nodiscard]] PlaybackProbe::Context context(const ConnectionPollItem& item) noexcept
    {return probe_.context(item);}

    [[nodiscard]] Drain drain(Queue& queue,const ConnectionPollItem& item,std::size_t budget,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text,
        ApplicationObserver observe=nullptr,void* context=nullptr)
    {
        if(!matches(item))return {Queue::DrainStatus::stale,0};
        CommandObservation state{probe_.context(item),observe,context};
        return queue.drain_commands(item,budget,assembled,text,&CommandObservation::receive,&state);
    }
    [[nodiscard]] bool confirm(const ConnectionPollItem& item,Time now) noexcept
    {
        return matches(item)&&set_.current(item,now)&&probe_.confirm(item)&&
            set_.confirm(handle_,epoch_,now);
    }
    [[nodiscard]] TrackedSendStatus request(Time now,std::span<char> scratch) noexcept
    {
        const auto p=set_.snapshot(handle_,now);
        if(!p||!p->transport||!matches(ConnectionPollItem{handle_,*p}))
            return TrackedSendStatus::not_ready;
        if(p->transport->normal_command||p->transport->low_command)
            return TrackedSendStatus::busy;
        return probe_.request(set_,*p,now,scratch);
    }
    [[nodiscard]] bool media_can_start(Time now) const noexcept
    {return !cleanup_pending_&&media_plan(now).has_value();}
    [[nodiscard]] bool media_requested() const noexcept {return cleanup_pending_;}
    [[nodiscard]] std::uint64_t media_request_id() const noexcept {return cleanup_pending_?media_serial_:0;}
    // Admission and publication each require proof for the current transport.
    [[nodiscard]] Start request_media_start(Queue& queue,Time now,
        typename Queue::MediaStart start,void* context)
    {
        const auto plan=media_plan(now);
        if(cleanup_pending_||!plan)return Start::not_ready;
        if(media_serial_==UINT64_MAX)return Start::decoder_failed;
        if(!queue.submit_media_start({handle_,*plan},now,start,context))return Start::decoder_failed;
        ++media_serial_;
        start_state_=StartState::starting;
        cleanup_pending_=true;
        return Start::pending;
    }
    [[nodiscard]] bool media_starting() const noexcept {return start_state_==StartState::starting;}
    [[nodiscard]] bool finish_media_start(std::uint64_t epoch,std::uint64_t attempt,bool success) noexcept
    {
        if(!media_starting()||epoch!=epoch_||attempt!=attempt_)return false;
        start_state_=success?StartState::ready:StartState::failed;
        return true;
    }
    // Only during service shutdown, after joining the worker queue. The
    // last poll round may have held a completion that was never dispatched.
    void discard_media_start_after_join() noexcept
    {if(media_starting())start_state_=StartState::failed;}
    [[nodiscard]] Start publish_media(Time now,std::uint64_t position_ns=0) noexcept
    {
        if(retiring_media_)return Start::not_ready;
        if(token_)return Start::started;
        if(!cleanup_pending_)return Start::not_ready;
        if(start_state_==StartState::failed)return Start::decoder_failed;
        if(start_state_!=StartState::ready||!media_plan(now))return Start::pending;
        token_=bindings_.attach(handle_,epoch_,attempt_,now,media_,VoiceCodec::opus_music,guard(),position_ns);
        if(token_)start_state_=StartState::idle;
        return token_?Start::started:Start::attach_failed;
    }
    // Explicit reason chosen by the caller; never infer timeout/kick/ban
    // from a generic I/O result. The transport is closed and the decoder
    // detached before the caller submits any process cleanup.
    [[nodiscard]] bool media_clean() const noexcept {return !active_&&!token_&&!cleanup_pending_;}
    [[nodiscard]] bool media_cleanup_pending() const noexcept {return retiring_media_&&!token_&&cleanup_pending_;}
    // On a live socket detach through the sink, which discards its staged
    // datagram as well as the reactor's held packet. A failure requires the
    // caller to close the transport before the next poll.
    [[nodiscard]] bool retire_media(Time now) noexcept
    {
        if(!cleanup_pending_)return true;
        if(token_&&!bindings_.retire(handle_,*token_,now))return false;
        token_.reset();retiring_media_=true;return true;
    }
    [[nodiscard]] bool finish_media_cleanup() noexcept
    {
        if(!media_cleanup_pending()||media_starting())return false;
        start_state_=StartState::idle;
        retiring_media_=false;cleanup_pending_=false;return true;
    }
    [[nodiscard]] bool retry(std::uint64_t old_epoch,Time now,const ReconnectLaunch& launch) noexcept
    {
        if(active_||cleanup_pending_||token_||old_epoch!=epoch_)return false;
        const auto p=set_.snapshot(handle_,now);
        if(!p||p->epoch!=old_epoch||p->phase!=ReconnectPhase::waiting||p->recover||
            !set_.retry(handle_,old_epoch,now,launch))return false;
        if(adopt(now))return true;
        // The freshly opened attempt is not allowed to continue unbound.
        const auto fresh=set_.snapshot(handle_,now);
        if(fresh&&fresh->epoch>old_epoch)(void)set_.stop(handle_,fresh->epoch);
        return false;
    }

    [[nodiscard]] Retire retire_transport(std::uint64_t epoch,Time now,
        std::optional<ReconnectReason> reason) noexcept
    {
        const auto p=set_.snapshot(handle_,now);
        if(!active_||epoch!=epoch_||!p||p->epoch!=epoch_||
            (p->phase!=ReconnectPhase::attempt&&p->phase!=ReconnectPhase::connected)||
            (p->transport?p->transport->attempt!=attempt_:!p->report_failure))
            return Retire::stale;
        // Reject new/held audio immediately, before any potentially blocking
        // decoder stop. Even a detach failure must not skip transport close.
        (void)probe_.close(handle_,epoch_,attempt_);
        bool detached=true;
        if(token_){detached=bindings_.detach(handle_,*token_);if(detached)token_.reset();}
        const bool closed=reason?set_.fail(handle_,epoch_,*reason,now):set_.stop(handle_,epoch_);
        if(!closed)return Retire::transport_failed;
        active_=false;
        retiring_media_=cleanup_pending_;
        if(!detached)return Retire::cleanup_failed;
        return Retire::retired;
    }
private:
    struct CommandObservation {
        PlaybackProbe::Context proof;
        ApplicationObserver observe;
        void* context;

        static bool receive(void* opaque,Type lane,const CommandSessionMessage& message,std::string_view wire) noexcept
        {
            auto& state=*static_cast<CommandObservation*>(opaque);
            if(!PlaybackProbe::receive(&state.proof,lane,message,wire))return false;
            if(state.observe&&message.status==SessionGateOutput::application&&
                state.proof.probe->guard().permits(state.proof.epoch))
                state.observe(state.context,lane,state.proof.probe->confirmed_client(),message,wire);
            return true;
        }
    };
    enum class StartState {idle,starting,ready,failed};
    [[nodiscard]] std::optional<OwnedReconnectPlan> media_plan(Time now) const noexcept
    {
        const auto plan=set_.snapshot(handle_,now);
        if(!plan||!plan->transport||!matches({handle_,*plan})||plan->phase!=ReconnectPhase::connected||
            plan->transport->phase!=OwnedConnectionPhase::connected||plan->recover||plan->report_failure||
            plan->confirm||plan->transport->needs_work||plan->transport->normal_command||
            plan->transport->low_command||plan->transport->write_interest||
            (plan->transport->deadline&&now>=*plan->transport->deadline)||!guard().permits(epoch_))return {};
        return plan;
    }
    [[nodiscard]] bool matches(const ConnectionPollItem& item) const noexcept
    {return active_&&item.handle==handle_&&item.plan.epoch==epoch_&&item.plan.transport&&
        item.plan.transport->attempt==attempt_;}
    PollSet& set_;
    Bindings& bindings_;
    NativePlaybackSession& media_;
    const ConnectionPollHandle handle_;
    const std::uint64_t channel_;
    std::array<char,28> uid_{};
    const bool configured_;
    PlaybackProbe probe_;
    std::optional<Token> token_;
    std::uint64_t epoch_=0,attempt_=0,media_serial_=0;
    StartState start_state_=StartState::idle;
    // The underlying pipeline preserves gain across stop/discontinuity.
    unsigned human_volume_=100;
    bool active_=false,cleanup_pending_=false,retiring_media_=false;
};
} // namespace mssv::ts
#endif
