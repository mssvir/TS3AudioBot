// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_PLAYBACK_SESSION_H
#define MSSV_NATIVE_PLAYBACK_SESSION_H

#include "mssv/pcm_fd_pump.h"
#include "mssv/icy_decoder_input.h"
#include "mssv/hls_decoder_input.h"
#include "mssv/process_session.h"
#include <cerrno>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <unistd.h>

namespace mssv {
// One owner drives this decoder and audio pipeline. Start/stop are bounded
// lifecycle operations. The shared event loop watches the returned read fd
// and monotonic deadline. Select discard for reactor-owned EOF so process
// finalization never joins a diagnostic stderr reader on the poll thread.
// The caller owns packet delivery and must not call tick again while a
// previously returned packet is awaiting transport acceptance.
class NativePlaybackSession final {
public:
    using Packet = NativeAudioPipeline::Packet;
    static constexpr std::uint64_t exit_wait_timeout_ns = 3'000'000'000;
    static constexpr std::uint64_t exit_check_interval_ns = 10'000'000;
    enum class Action { idle, paused, wait, packet, completed, failed, invalid_time };
    enum class Stderr { capture_duration, discard };
    struct Step {
        Action action;
        bool immediate = false;
        int read_fd = -1;
        std::optional<std::uint64_t> deadline_ns;
        int error = 0;
        int32_t exit_kind = MSSV_SESSION_EXIT_UNKNOWN;
        int32_t exit_value = 0;
        std::size_t discarded_tail = 0;
    };
    struct Start {
        int32_t status;
        int32_t error;
        std::uint32_t retry_after_ms;
    };

    explicit NativePlaybackSession(unsigned channels, int32_t bitrate,
        Stderr stderr_mode = Stderr::capture_duration) noexcept
        : pipeline_(channels, bitrate), stderr_mode_(stderr_mode) {}

    NativePlaybackSession(const NativePlaybackSession&) = delete;
    NativePlaybackSession& operator=(const NativePlaybackSession&) = delete;
    NativePlaybackSession(NativePlaybackSession&&) = delete;
    NativePlaybackSession& operator=(NativePlaybackSession&&) = delete;

    [[nodiscard]] Start start(const char* executable, const char* const* args,
                              std::uint32_t count) noexcept
    {
        return start_impl(executable,args,count,0);
    }

    // The launching worker owns the admitted fd until posix_spawn returns.
    [[nodiscard]] Start start_file(const char* executable,const char* const* args,
        std::uint32_t count,int fd) noexcept
    {
        if(fd<3)return {MSSV_SESSION_INVALID_ARGUMENT,EINVAL,0};
        return start_impl(executable,args,count,0,fd);
    }

    // ICY caller owns the HTTP transport and supplies bounded wire chunks.
    // Existing file/HLS start remains unchanged. The input fd is owned only
    // by this session, and stop/fail always closes it.
    [[nodiscard]] Start start_icy(const char* executable,const char* const* args,
        std::uint32_t count,std::uint32_t interval) noexcept
    {
        if (!interval) return {MSSV_SESSION_SPAWN_FAILED,EINVAL,0};
        return start_impl(executable,args,count,interval);
    }
    using IcyResult=IcyDecoderInput::Result;
    [[nodiscard]] int icy_writable_fd() const noexcept {return icy_?icy_->writable_fd():-1;}
    [[nodiscard]] IcyResult feed_icy(std::span<const std::uint8_t> wire,
        IcyDecoderInput::Metadata metadata=nullptr,void* context=nullptr) noexcept
    {
        if(!icy_||terminal_)return {IcyDecoderInput::State::failed,0,EINVAL};
        const auto result=icy_->feed(wire,metadata,context);
        if(result.state==IcyDecoderInput::State::failed)(void)fail(result.error);
        return result;
    }
    [[nodiscard]] IcyResult flush_icy() noexcept
    {
        if(!icy_||terminal_)return {IcyDecoderInput::State::failed,0,EINVAL};
        const auto result=icy_->flush();
        if(result.state==IcyDecoderInput::State::failed)(void)fail(result.error);
        return result;
    }
    [[nodiscard]] IcyResult finish_icy() noexcept
    {
        if(!icy_||terminal_)return {IcyDecoderInput::State::failed,0,EINVAL};
        const auto result=icy_->finish();
        if(result.state==IcyDecoderInput::State::failed)(void)fail(result.error);
        return result;
    }
    // Only forced pipe-only TS/MOV input; no playlist URL reaches FFmpeg.
    [[nodiscard]] Start start_hls(const char* executable,std::uint64_t generation,
        audio::FfmpegFileFormat format,std::uint64_t discontinuity)noexcept
    {
        if(!generation||(format!=audio::FfmpegFileFormat::mpegts&&format!=audio::FfmpegFileFormat::m4a))
            return {MSSV_SESSION_INVALID_ARGUMENT,EINVAL,0};
        try{
            const auto args=audio::ffmpeg_file_pipe_args(format);
            if(!args||args->size()>64)return {MSSV_SESSION_INVALID_ARGUMENT,EINVAL,0};
            std::array<const char*,64> argv{};
            for(std::size_t i=0;i<args->size();++i)argv[i]=(*args)[i].c_str();
            return start_impl(executable,argv.data(),static_cast<std::uint32_t>(args->size()),0,-1,
                generation,format,discontinuity);
        }catch(...){return {MSSV_SESSION_SPAWN_FAILED,ENOMEM,0};}
    }
    [[nodiscard]] bool hls_input_active()const noexcept{return hls_&&!terminal_;}
    [[nodiscard]] int hls_writable_fd()const noexcept{return hls_&&!paused_?hls_->writable_fd():-1;}
    [[nodiscard]] HlsDecoderInput::Stage stage_hls(std::uint64_t generation,std::uint64_t sequence,
        std::uint64_t discontinuity,audio::FfmpegDescriptor& init,audio::FfmpegDescriptor& media)noexcept
    {
        return hls_&&!terminal_?hls_->stage(generation,sequence,discontinuity,init,media):HlsDecoderInput::Stage::closed;
    }
    [[nodiscard]] HlsDecoderInput::Result pump_hls(std::uint64_t generation)noexcept
    {
        if(!hls_||terminal_)return {HlsDecoderInput::State::failed,0,EINVAL};
        if(paused_)return {HlsDecoderInput::State::blocked};
        const auto result=hls_->pump(generation);
        if(result.state==HlsDecoderInput::State::failed)(void)fail(result.error);
        return result;
    }
    [[nodiscard]] HlsDecoderInput::Result finish_hls(std::uint64_t generation)noexcept
    {
        if(!hls_||terminal_)return {HlsDecoderInput::State::failed,0,EINVAL};
        return hls_->finish(generation);
    }
private:
    [[nodiscard]] Start start_impl(const char* executable,const char* const* args,
        std::uint32_t count,std::uint32_t icy_interval,int input_fd=-1,
        std::uint64_t hls_generation=0,audio::FfmpegFileFormat hls_format=audio::FfmpegFileFormat::mpegts,
        std::uint64_t hls_discontinuity=0) noexcept
    {
        if (session_) return {MSSV_SESSION_SPAWN_FAILED, EBUSY, 0};
        if (!pipeline_.valid() || !pipeline_.stop())
            return {MSSV_SESSION_SPAWN_FAILED, EIO, 0};
        mssv_process_session* raw = nullptr;
        Start result{MSSV_SESSION_SPAWN_FAILED, 0, 0};
        const auto open = stderr_mode_ == Stderr::discard ? mssv_session_open_quiet : mssv_session_open;
        result.status = input_fd>=0 ? mssv_session_open_quiet_file(executable,args,count,input_fd,
            &raw,&result.error,&result.retry_after_ms) : open(executable,args,count,&raw,&result.error,&result.retry_after_ms);
        if (result.status != MSSV_SESSION_STARTED) return result;
        session_.reset(raw);
        const int in = mssv_session_take_stdin(raw);
        if(icy_interval){
            icy_.reset(new(std::nothrow) IcyDecoderInput(in,icy_interval));
            if(!icy_){if(in>=0)(void)close(in);(void)fail(ENOMEM);return {MSSV_SESSION_SPAWN_FAILED,ENOMEM,0};}
            if(!icy_->valid()){(void)fail(EIO);return {MSSV_SESSION_SPAWN_FAILED,EIO,0};}
        } else if(hls_generation){
            audio::FfmpegDescriptor fd(in);
            hls_.reset(new(std::nothrow) HlsDecoderInput(std::move(fd),hls_generation,hls_format,hls_discontinuity));
            if(!hls_){(void)fail(ENOMEM);return {MSSV_SESSION_SPAWN_FAILED,ENOMEM,0};}
            if(!hls_->valid()){(void)fail(EIO);return {MSSV_SESSION_SPAWN_FAILED,EIO,0};}
        } else if (in >= 0) (void)close(in);
        pump_.emplace(mssv_session_take_stdout(raw));
        if (!pump_->valid()) {
            fail(EIO);
            return {MSSV_SESSION_SPAWN_FAILED, EIO, 0};
        }
        terminal_.reset();
        exit_wait_start_.reset();
        eof_ = false;
        paused_ = false;
        discarded_tail_ = 0;
        pipeline_.resume();
        return result;
    }

public:
    // Serialized track replacement/seek. Owner must detach from any
    // reactor first, which discards its held packet. Never spawn the
    // replacement if cleanup fails; failed spawn leaves an idle source.
    [[nodiscard]] Start replace(const char* executable,const char* const* args,
        std::uint32_t count,std::uint32_t grace_ms,std::uint32_t kill_ms) noexcept
    {
        const auto error=stop(grace_ms,kill_ms);
        if(error!=0)return {MSSV_SESSION_SPAWN_FAILED,error,0};
        return start(executable,args,count);
    }

    void pause() noexcept
    {
        paused_ = true;
        pipeline_.pause();
    }
    void resume() noexcept
    {
        if (session_ && !terminal_) {
            paused_ = false;
            pipeline_.resume();
        }
    }

    [[nodiscard]] bool set_gain(float value) noexcept { return pipeline_.set_gain(value); }
    [[nodiscard]] bool set_human_volume(float value) noexcept { return pipeline_.set_human_volume(value); }
    [[nodiscard]] bool set_bitrate(int32_t value) noexcept { return pipeline_.set_bitrate(value); }

    // Stop (also used before replacing the decoder on seek). Cleanup
    // failure retains the session handle so the owner can explicitly retry.
    [[nodiscard]] int32_t stop(std::uint32_t grace_ms, std::uint32_t kill_ms) noexcept
    {
        if (grace_ms > 10000 || kill_ms > 10000) return EINVAL;
        paused_ = true;
        const bool reset = pipeline_.stop();
        icy_.reset();
        hls_.reset();
        pump_.reset();
        if (session_) {
            const auto code = mssv_session_stop(session_.get(), grace_ms, kill_ms);
            if (code != 0) { fail(code); return code; }
            session_.reset();
        }
        terminal_.reset();
        exit_wait_start_.reset();
        eof_ = false;
        discarded_tail_ = 0;
        return reset ? 0 : EIO;
    }

    [[nodiscard]] Step tick(std::uint64_t now_ns, Packet& out) noexcept
    {
        out.size = 0;
        if ((seen_time_ && now_ns < last_now_) ||
            now_ns > std::numeric_limits<std::uint64_t>::max() - AudioPacketScheduler::period_ns)
            return make(Action::invalid_time);
        seen_time_ = true;
        last_now_ = now_ns;
        if (terminal_) return *terminal_;
        if (!session_) return make(Action::idle);
        if (paused_) return make(Action::paused);

        auto input = PcmFdPump::State::end;
        if (!eof_) {
            const auto read = pump_->pump(pipeline_);
            input = read.state;
            if (input == PcmFdPump::State::failed) return fail(read.error);
            if (input == PcmFdPump::State::end) {
                if(hls_&&!hls_->ended())return fail(EPIPE);
                eof_ = true;
                discarded_tail_ = read.discarded_tail;
            }
        }
        const auto output = pipeline_.poll(now_ns, out);
        if (output.status == NativeAudioPipeline::Output::failed) return fail(EIO);
        if (output.schedule.action == AudioPacketScheduler::Action::invalid_time)
            return make(Action::invalid_time);
        if (output.status == NativeAudioPipeline::Output::drained) {
            // PCM EOF alone is not success. Wait for group cleanup and
            // preserve the actual exit code/signal, without blocking tick.
            const auto finalized = mssv_session_poll_exit(session_.get());
            if (finalized < 0) return fail(EIO);
            if (finalized == 0) {
                if (!exit_wait_start_) exit_wait_start_ = now_ns;
                if (now_ns - *exit_wait_start_ >= exit_wait_timeout_ns)
                    return fail(ETIMEDOUT);
                auto wait = make(Action::wait);
                wait.deadline_ns = now_ns + exit_check_interval_ns;
                return wait;
            }
            int32_t kind = MSSV_SESSION_EXIT_UNKNOWN, value = 0;
            const auto known = mssv_session_exit_result(session_.get(), &kind, &value);
            auto result = make(known == 1 && kind == MSSV_SESSION_EXIT_CODE && value == 0
                ? Action::completed : Action::failed);
            result.error = result.action == Action::failed ? EIO : 0;
            result.exit_kind = kind;
            result.exit_value = value;
            result.discarded_tail = discarded_tail_;
            terminal_ = result;
            return result;
        }
        const auto decision = output.schedule;
        auto result = make(decision.action == AudioPacketScheduler::Action::packet
            ? Action::packet : Action::wait);
        if (decision.action == AudioPacketScheduler::Action::packet ||
            decision.action == AudioPacketScheduler::Action::wait_deadline)
            result.deadline_ns = decision.deadline_ns;
        if (!eof_ && pipeline_.queued() < AudioPacketScheduler::queue_capacity) {
            if (input == PcmFdPump::State::wait_readable)
                result.read_fd = pump_->fd();
            else
                result.immediate = true;
        }
        return result;
    }

private:
    static Step make(Action action) noexcept
    {
        return {action, false, -1, std::nullopt, 0, MSSV_SESSION_EXIT_UNKNOWN, 0, 0};
    }
    Step fail(int error) noexcept
    {
        pause();
        icy_.reset();
        hls_.reset();
        pump_.reset();
        auto result = make(Action::failed);
        result.error = error != 0 ? error : EIO;
        result.discarded_tail = discarded_tail_;
        terminal_ = result;
        return result;
    }

    std::unique_ptr<mssv_process_session, decltype(&mssv_session_destroy)> session_{nullptr, mssv_session_destroy};
    NativeAudioPipeline pipeline_;
    const Stderr stderr_mode_;
    std::unique_ptr<IcyDecoderInput> icy_;
    std::unique_ptr<HlsDecoderInput> hls_;
    std::optional<PcmFdPump> pump_;
    std::optional<Step> terminal_;
    std::optional<std::uint64_t> exit_wait_start_;
    std::uint64_t last_now_ = 0;
    std::size_t discarded_tail_ = 0;
    bool seen_time_ = false;
    bool paused_ = true;
    bool eof_ = false;
};
} // namespace mssv
#endif
