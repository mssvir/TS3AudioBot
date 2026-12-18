// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_PLAYBACK_VOICE_SINK_H
#define MSSV_TS_PLAYBACK_VOICE_SINK_H
#include "mssv/playback_reactor.h"
#include "mssv/ts_connection_poll_set.h"

namespace mssv::ts {
// Serialized owner adapter for normal outgoing audio. Caller establishes
// channel/codec permission before attachment and detaches before revocation.
// Immutable slot generation, epoch and attempt prohibit rebinding old
// audio across reconnect. Poll set and clock context outlive this sink.
// No worker, buffering, network I/O or allocation here.
//
// accepted means copied into the sole pending slot, NOT transmitted.
// Busy retains the reactor's held packet. Never poll UDP writability for
// busy: an ACK or command may own the slot. The owner calls
// notify_writable(token,-1) after relevant connection progress, or
// detaches on lifecycle failure.
template<class PollSet>
class PlaybackVoiceSink final : public AudioPacketSink {
public:
    using Time=typename PollSet::Time;
    using Clock=Time(*)(void*) noexcept;
    PlaybackVoiceSink(PollSet& set,ConnectionPollHandle handle,std::uint64_t epoch,
        std::uint64_t attempt,VoiceCodec codec,Clock clock=nullptr,void* context=nullptr) noexcept
        :set_(set),handle_(handle),epoch_(epoch),attempt_(attempt),codec_(codec),
         clock_(clock?clock:&system_time),context_(context) {}
    PlaybackVoiceSink(const PlaybackVoiceSink&)=delete;
    PlaybackVoiceSink& operator=(const PlaybackVoiceSink&)=delete;
    Result send(std::span<const std::uint8_t> packet) noexcept override
    {
        if(packet.empty()||!epoch_||!attempt_)return Result::failed;
        switch(set_.stage_voice(handle_,epoch_,attempt_,clock_(context_),codec_,packet)){
        case VoiceStageStatus::staged:return Result::accepted;
        case VoiceStageStatus::busy:return Result::would_block;
        case VoiceStageStatus::not_ready:
        case VoiceStageStatus::rejected:
        case VoiceStageStatus::failed:return Result::failed;
        }
        return Result::failed;
    }
private:
    static Time system_time(void*) noexcept {return InitState::Clock::now();}
    PollSet& set_;
    const ConnectionPollHandle handle_;
    const std::uint64_t epoch_,attempt_;
    const VoiceCodec codec_;
    const Clock clock_;
    void* const context_;
};
} // namespace mssv::ts
#endif
