// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_GUARDED_PLAYBACK_OWNER_H
#define MSSV_TS_GUARDED_PLAYBACK_OWNER_H
#include "mssv/ts_playback_bindings.h"
#include "mssv/ts_playback_probe.h"
#include "mssv/ts_connection_work_queue.h"

namespace mssv::ts {
// One guarded bot's owner state on the common poll set and reactor.
// No implicit retry, endpoint resolution, credentials, worker or allocation
// in this adapter. The caller owns the queue, dispatch loop, player and
// trusted launch parameters, handles all errors before another poll, and
// must explicitly retire before destruction. Borrowed objects outlive it.
// Decoder spawn/stop may block for their existing bounded cleanup interval.
template<class Queue,class Reactor>
class GuardedPlaybackOwner final {
public:
    using PollSet=typename Queue::PollSet;
    using Bindings=PlaybackBindings<PollSet,Reactor>;
    using Time=typename PollSet::Time;
    using Token=typename Reactor::Token;
    using Drain=typename Queue::CommandDrain;
    enum class Start {started,not_ready,decoder_failed,attach_failed};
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
    [[nodiscard]] const ChannelPlaybackGuard& guard() const noexcept {return probe_.guard();}
    [[nodiscard]] bool pending() const noexcept {return probe_.pending();}
    [[nodiscard]] PlaybackProbe::Context context(const ConnectionPollItem& item) noexcept
    {return probe_.context(item);}

    [[nodiscard]] Drain drain(Queue& queue,const ConnectionPollItem& item,std::size_t budget,
        std::span<std::uint8_t> assembled,std::span<std::uint8_t> text)
    {
        if(!matches(item))return {Queue::DrainStatus::stale,0};
        auto ctx=probe_.context(item);
        return queue.drain_commands(item,budget,assembled,text,&PlaybackProbe::receive,&ctx);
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
    // No decoder spawn before the matching verified channel proof. A failed
    // spawn can retain a process handle, so retirement must clean it too.
    [[nodiscard]] Start start_media(Time now,const char* executable,
        const char* const* args,std::uint32_t count) noexcept
    {
        const auto p=set_.snapshot(handle_,now);
        if(token_||cleanup_pending_||!p||!p->transport||
            !matches(ConnectionPollItem{handle_,*p})||
            p->phase!=ReconnectPhase::connected||p->transport->phase!=OwnedConnectionPhase::connected||
            p->recover||p->report_failure||p->confirm||p->transport->needs_work||
            p->transport->normal_command||p->transport->low_command||p->transport->write_interest||
            !guard().permits(epoch_))return Start::not_ready;
        cleanup_pending_=true;
        if(media_.start(executable,args,count).status!=MSSV_SESSION_STARTED)return Start::decoder_failed;
        token_=bindings_.attach(handle_,epoch_,attempt_,InitState::Clock::now(),media_,
            VoiceCodec::opus_music,guard());
        return token_?Start::started:Start::attach_failed;
    }
    // Explicit reason chosen by the caller; never infer timeout/kick/ban
    // from a generic I/O result. Stop/revoke the matching transport before
    // decoder cleanup. A cleanup failure blocks retry until explicitly reaped.
    [[nodiscard]] Retire fail(std::uint64_t epoch,Time now,ReconnectReason reason) noexcept
    {return retire(epoch,now,reason);}
    [[nodiscard]] Retire stop(std::uint64_t epoch,Time now) noexcept
    {return retire(epoch,now,std::nullopt);}
    [[nodiscard]] bool cleanup_media() noexcept
    {
        if(active_||token_)return false;
        if(!cleanup_pending_)return true;
        if(media_.stop(100,1000)!=0)return false;
        cleanup_pending_=false;return true;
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

private:
    [[nodiscard]] bool matches(const ConnectionPollItem& item) const noexcept
    {return active_&&item.handle==handle_&&item.plan.epoch==epoch_&&item.plan.transport&&
        item.plan.transport->attempt==attempt_;}
    [[nodiscard]] Retire retire(std::uint64_t epoch,Time now,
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
        if(!detached||!cleanup_media())return Retire::cleanup_failed;
        return Retire::retired;
    }
    PollSet& set_;
    Bindings& bindings_;
    NativePlaybackSession& media_;
    const ConnectionPollHandle handle_;
    const std::uint64_t channel_;
    std::array<char,28> uid_{};
    const bool configured_;
    PlaybackProbe probe_;
    std::optional<Token> token_;
    std::uint64_t epoch_=0,attempt_=0;
    bool active_=false,cleanup_pending_=false;
};
} // namespace mssv::ts
#endif
