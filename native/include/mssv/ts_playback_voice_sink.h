// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_PLAYBACK_VOICE_SINK_H
#define MSSV_TS_PLAYBACK_VOICE_SINK_H
#include "mssv/playback_reactor.h"
#include "mssv/ts_connection_poll_set.h"
#include "mssv/ts_channel_membership.h"
#include <concepts>
#include <utility>
#include <vector>

namespace mssv::ts {
struct ChannelVoiceDestination {};

class WhisperDestination final {
public:
    // Copy only the selected IDs during setup. External target lists can
    // change while the attached sink is holding a packet behind an ACK.
    [[nodiscard]] static std::optional<WhisperDestination> copy(
        std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients)
    {
        if(!whisper_audio_offset(channels.size(),clients.size()))return std::nullopt;
        return WhisperDestination(channels,clients);
    }
    [[nodiscard]] std::span<const std::uint64_t> channels() const noexcept {return channels_;}
    [[nodiscard]] std::span<const std::uint16_t> clients() const noexcept {return clients_;}
private:
    WhisperDestination(std::span<const std::uint64_t> channels,std::span<const std::uint16_t> clients)
    {
        if(!channels.empty())channels_.assign(channels.begin(),channels.end());
        if(!clients.empty())clients_.assign(clients.begin(),clients.end());
    }
    std::vector<std::uint64_t> channels_;
    std::vector<std::uint16_t> clients_;
};

struct GroupWhisperDestination {
    WhisperGroupType type;
    WhisperGroupTarget target;
    std::uint64_t id;
};

// Serialized owner adapter for outgoing audio. Caller establishes codec and
// destination permissions before attachment and detaches before revocation.
// Immutable slot generation, epoch and attempt prohibit rebinding old
// audio across reconnect. The destination is fixed for the same lifetime.
// Poll set and clock context outlive the sink. Sending adds no worker,
// packet buffer, network I/O or allocation.
//
// accepted means copied into the sole pending slot, NOT transmitted.
// Busy retains the reactor's held packet. An ACK or command may own the
// slot. The owner forwards accepted sends after processing lifecycle and
// control events. Detach on lifecycle failure.
template<class PollSet,class Destination=ChannelVoiceDestination>
    requires (std::same_as<Destination,ChannelVoiceDestination>||
              std::same_as<Destination,WhisperDestination>||
              std::same_as<Destination,GroupWhisperDestination>)
class PlaybackVoiceSink final : public AudioPacketSink {
public:
    using Time=typename PollSet::Time;
    using Clock=Time(*)(void*) noexcept;
    PlaybackVoiceSink(PollSet& set,ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,VoiceCodec codec,Clock clock=nullptr,void* context=nullptr) noexcept
        requires std::same_as<Destination,ChannelVoiceDestination>
        :PlaybackVoiceSink(set,handle,epoch,attempt,codec,ChannelVoiceDestination{},clock,context) {}
    // The guard is borrowed from the serialized owner and must outlive
    // this sink. Recheck permission even when retrying a held packet.
    PlaybackVoiceSink(PollSet& set,ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,VoiceCodec codec,const ChannelPlaybackGuard& guard,
        Clock clock=nullptr,void* context=nullptr) noexcept
        requires std::same_as<Destination,ChannelVoiceDestination>
        :PlaybackVoiceSink(set,handle,epoch,attempt,codec,clock,context) {guard_=&guard;}
    PlaybackVoiceSink(PollSet& set,ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,VoiceCodec codec,Destination destination,
        Clock clock=nullptr,void* context=nullptr) noexcept
        :set_(set),handle_(handle),epoch_(epoch),attempt_(attempt),codec_(codec),
         clock_(clock?clock:&system_time),context_(context),destination_(std::move(destination)) {}
    PlaybackVoiceSink(const PlaybackVoiceSink&)=delete;
    PlaybackVoiceSink& operator=(const PlaybackVoiceSink&)=delete;
    // Single-owner track boundary: retire this binding before creating a
    // replacement. Never call with another producer sharing this transport.
    // On failure the owner must not poll/send or start a replacement until
    // the connection has been safely closed or the boundary retried.
    template<class Reactor>
    [[nodiscard]] bool retire_track(Reactor& reactor,typename Reactor::Token token) noexcept
    {return retire_track(reactor,token,clock_(context_));}

    template<class Reactor>
    [[nodiscard]] bool retire_track(Reactor& reactor,typename Reactor::Token token,Time now) noexcept
    {
        if(retired_||!reactor.attached_to(token,*this))return false;
        if(!set_.discard_staged_voice(handle_,epoch_,attempt_,now))return false;
        retired_=true;
        return reactor.detach(token);
    }
    // Pass the matching item and result once from a fresh owner iteration.
    // A receive, a blocked send or another connection cannot wake this sink.
    template<class Reactor>
    [[nodiscard]] bool notify_after_send(Reactor& reactor,typename Reactor::Token token,
        const ConnectionPollItem& item,const ConnectionDispatch& dispatch) const noexcept
    {
        return !retired_&&item.handle==handle_&&item.plan.epoch==epoch_&&
            item.plan.phase==ReconnectPhase::connected&&item.plan.transport&&
            item.plan.transport->attempt==attempt_&&dispatch.kind==ConnectionDispatchKind::io&&
            dispatch.io&&dispatch.io->datagram_sent&&reactor.notify_writable(token,*this);
    }
    Result send(std::span<const std::uint8_t> packet) noexcept override
    {
        if(retired_||packet.empty()||!epoch_||!attempt_||(guard_&&!guard_->permits(epoch_)))return Result::failed;
        switch(stage(clock_(context_),packet)){
        case VoiceStageStatus::staged:return Result::accepted;
        case VoiceStageStatus::busy:return Result::would_block;
        case VoiceStageStatus::not_ready:
        case VoiceStageStatus::rejected:
        case VoiceStageStatus::failed:return Result::failed;
        }
        return Result::failed;
    }
private:
    [[nodiscard]] VoiceStageStatus stage(Time now,std::span<const std::uint8_t> packet) noexcept
    {
        if constexpr(std::same_as<Destination,WhisperDestination>)
            return set_.stage_whisper(handle_,epoch_,attempt_,now,codec_,
                destination_.channels(),destination_.clients(),packet);
        else if constexpr(std::same_as<Destination,GroupWhisperDestination>)
            return set_.stage_group_whisper(handle_,epoch_,attempt_,now,codec_,
                destination_.type,destination_.target,destination_.id,packet);
        else
            return set_.stage_voice(handle_,epoch_,attempt_,now,codec_,packet);
    }
    static Time system_time(void*) noexcept {return InitState::Clock::now();}
    PollSet& set_;
    const ConnectionPollHandle handle_;
    const std::uint64_t epoch_,attempt_;
    const VoiceCodec codec_;
    const Clock clock_;
    void* const context_;
    [[no_unique_address]] const Destination destination_;
    bool retired_=false;
    const ChannelPlaybackGuard* guard_=nullptr;
};
} // namespace mssv::ts
#endif
