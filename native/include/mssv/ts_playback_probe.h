// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_PLAYBACK_PROBE_H
#define MSSV_TS_PLAYBACK_PROBE_H
#include "mssv/ts_connection_poll_set.h"
#include "mssv/ts_channel_membership.h"

namespace mssv::ts {
// One owner policy per registered connection. No I/O, allocation, worker,
// implicit retry or credential retention. Bind the actual fresh transport
// before draining commands. A callback context captures its handle, epoch
// and attempt; a stale callback cannot modify the current proof.
// The owner must close the matching transport on rejection before polling
// again, discard held audio and stop its decoder. Reuse only with the same
// registered connection and a strictly newer logical epoch/attempt.
class PlaybackProbe final {
public:
    static constexpr std::uint64_t token=1;
    struct Context {
        PlaybackProbe* probe;
        ConnectionPollHandle handle;
        std::uint64_t epoch,attempt;
    };
    PlaybackProbe()=default;
    PlaybackProbe(const PlaybackProbe&)=delete;
    PlaybackProbe& operator=(const PlaybackProbe&)=delete;
    [[nodiscard]] bool begin_attempt(ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,std::uint64_t channel,std::string_view uid) noexcept
    {
        if(active_||!handle.generation||!epoch||!attempt||
            (epoch_&&(handle!=handle_||epoch<=epoch_||attempt<=attempt_))||
            (channel&&uid.size()!=uid_.size()))return false;
        handle_=handle;epoch_=epoch;attempt_=attempt;channel_=channel;
        uid_.fill(0);
        if(channel)std::copy(uid.begin(),uid.end(),uid_.begin());
        client_=0;pending_.reset();confirmed_=false;active_=true;return true;
    }
    [[nodiscard]] Context context(const ConnectionPollItem& item) noexcept
    {return {this,item.handle,item.plan.epoch,item.plan.transport?item.plan.transport->attempt:0};}
    [[nodiscard]] bool matches(ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt) const noexcept
    {return active_&&handle==handle_&&epoch==epoch_&&attempt==attempt_;}
    [[nodiscard]] std::uint64_t epoch() const noexcept {return epoch_;}
    [[nodiscard]] std::uint16_t confirmed_client() const noexcept {return confirmed_?client_:0;}
    [[nodiscard]] bool pending() const noexcept {return pending_.has_value();}
    [[nodiscard]] const ChannelPlaybackGuard& guard() const noexcept {return guard_;}
    [[nodiscard]] bool confirm(const ConnectionPollItem& item) noexcept
    {
        if(!item.plan.transport||!matches(item.handle,item.plan.epoch,item.plan.transport->attempt)||
            !item.plan.confirm||!client_||confirmed_)return false;
        if(channel_&&!guard_.begin(epoch_,client_,channel_,token,{uid_.data(),uid_.size()}))return false;
        confirmed_=true;return true;
    }
    // Called after ordered command drain and lifecycle confirmation. Record
    // both the opaque token AND actual return-code identity on staging.
    // The exclusive transport response lane handles expiry and correlation.
    template<class PollSet>
    [[nodiscard]] TrackedSendStatus request(PollSet& set,const OwnedReconnectPlan& plan,
        typename PollSet::Time now,std::span<char> scratch) noexcept
    {
        using R=TrackedSendStatus;
        if(!confirmed_||!plan.transport||plan.phase!=ReconnectPhase::connected||
            !matches(handle_,plan.epoch,plan.transport->attempt))return R::not_ready;
        if(channel_&&guard_.state()==ChannelPlaybackState::revoked)return R::rejected;
        if(pending_||plan.transport->write_interest)return R::busy;
        std::array<char,5> digits{};
        const auto n=std::to_chars(digits.data(),digits.data()+digits.size(),client_);
        if(n.ec!=std::errc{})return R::failed;
        const std::array<CommandField,1> fields{{{"clid",{digits.data(),static_cast<std::size_t>(n.ptr-digits.data())}}}};
        const auto result=set.request(handle_,epoch_,attempt_,now,"clientinfo",fields,token,
            ConnectionClock::idle_timeout_ms,scratch);
        if(result.status==R::staged){
            if(!result.request||result.request->token!=token||!result.request->code){revoke();return R::failed;}
            pending_=result.request->code;
        }
        return result.status;
    }
    static bool receive(void* opaque,Type lane,const CommandSessionMessage& message,
        std::string_view wire) noexcept
    {
        if(!opaque)return false;
        const auto& ctx=*static_cast<const Context*>(opaque);
        if(!ctx.probe||!ctx.probe->matches(ctx.handle,ctx.epoch,ctx.attempt))return false;
        return ctx.probe->consume(lane,message,wire);
    }
    [[nodiscard]] bool close(ConnectionPollHandle handle,std::uint64_t epoch,std::uint64_t attempt) noexcept
    {
        if(!matches(handle,epoch,attempt))return false;
        revoke();active_=false;client_=0;uid_.fill(0);return true;
    }
private:
    void revoke() noexcept {guard_.close(epoch_);pending_.reset();confirmed_=false;}
    [[nodiscard]] bool consume(Type lane,const CommandSessionMessage& message,std::string_view wire) noexcept
    {
        using M=SessionGateOutput;
        if(message.status==M::pre_confirmation)return !confirmed_&&!client_;
        if(message.status==M::confirmed){
            const auto server=parse_initserver(wire);
            if(lane!=Type::command||confirmed_||client_||!server)return false;
            client_=server->client_id;return client_!=0;
        }
        if(message.status!=M::application||!confirmed_)return false;
        if(channel_&&!guard_.observe(epoch_,wire)){revoke();return false;}
        if(message.response&&message.response->kind==ResponseInput::completed&&
            message.response->request&&message.response->request->token==token){
            if(!pending_||*pending_!=message.response->request->code){revoke();return false;}
            pending_.reset();
            if(channel_){
                const bool valid=guard_.state()==ChannelPlaybackState::awaiting_snapshot?
                    guard_.confirm_snapshot(epoch_,*message.response):
                    verify_self_channel_snapshot(*message.response,token,channel_,{uid_.data(),uid_.size()},client_);
                if(!valid){revoke();return false;}
            }
        }
        return true;
    }
    ConnectionPollHandle handle_{};
    std::uint64_t epoch_=0,attempt_=0,channel_=0;
    std::array<char,28> uid_{};
    std::uint16_t client_=0;
    std::optional<std::uint32_t> pending_;
    bool active_=false,confirmed_=false;
    ChannelPlaybackGuard guard_;
};
} // namespace mssv::ts
#endif
