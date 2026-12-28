// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_AUDIO_PIPELINE_H
#define MSSV_NATIVE_AUDIO_PIPELINE_H

#include "mssv/audio_packet_scheduler.h"
#include "mssv/native_audio_values.h"
#include "mssv/opus_stream.h"
#include "mssv/pcm_processing.h"
#include "mssv/pcm_frame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace mssv {
// Source- and transport-independent experimental PCM -> gain -> Opus ->
// deadline queue. Single owner per stream; no blocking, I/O or worker.
// The caller retains unconsumed input on backpressure and serializes
// control changes with ingestion and packet delivery.
class NativeAudioPipeline final {
public:
    using Packet = AudioPacketScheduler::Packet;
    using Poll = AudioPacketScheduler::Poll;
    enum class Input { accepted, backpressure, invalid, finished, failed };
    struct Feed { Input status; std::size_t consumed; };
    enum class Output { scheduled, drained, failed };
    struct Delivery { Output status; Poll schedule; };

    explicit NativeAudioPipeline(unsigned channels, std::int32_t bitrate) noexcept
        : frame_(channels)
    {
        mssv_opus_stream* raw = nullptr;
        if (mssv_opus_create(channels, bitrate, &raw) == MSSV_OPUS_NEED_MORE)
            encoder_.reset(raw);
        failed_ = !encoder_ || !frame_.valid();
    }

    NativeAudioPipeline(const NativeAudioPipeline&) = delete;
    NativeAudioPipeline& operator=(const NativeAudioPipeline&) = delete;
    NativeAudioPipeline(NativeAudioPipeline&&) = delete;
    NativeAudioPipeline& operator=(NativeAudioPipeline&&) = delete;

    [[nodiscard]] bool valid() const noexcept { return encoder_ && !failed_; }
    [[nodiscard]] std::size_t queued() const noexcept { return scheduler_.queued(); }
    [[nodiscard]] std::size_t pending_pcm_bytes() const noexcept { return frame_.pending(); }

    [[nodiscard]] bool set_gain(float gain) noexcept
    {
        if (!valid() || !std::isfinite(gain) || gain < 0.0f) return false;
        gain_ = gain;
        return true;
    }

    // Human-facing volume uses the legacy 40 dB logarithmic scale.
    [[nodiscard]] bool set_human_volume(float value) noexcept
    {
        if(!std::isfinite(value))return false;
        return set_gain(human_volume_to_factor(value));
    }

    [[nodiscard]] bool set_bitrate(std::int32_t bitrate) noexcept
    {
        if (!valid() || bitrate < 1000 || bitrate > 255000) return false;
        if (mssv_opus_set_bitrate(encoder_.get(), bitrate) != MSSV_OPUS_NEED_MORE) {
            fail();
            return false;
        }
        return true;
    }

    // Consume a bounded input prefix; encode as many complete frames as
    // queue capacity allows. Gain is sampled when a complete frame is
    // encoded; already queued packets retain their encoded gain/bitrate.
    [[nodiscard]] Feed push(std::span<const std::uint8_t> input) noexcept
    {
        if (!valid()) return {Input::failed, 0};
        if (finished_) return {Input::finished, 0};
        if (input.size() > MSSV_OPUS_MAX_INPUT) return {Input::invalid, 0};
        std::size_t consumed = 0;
        while (consumed < input.size()) {
            if (scheduler_.queued() == AudioPacketScheduler::queue_capacity)
                return {Input::backpressure, consumed};
            consumed += frame_.append(input.subspan(consumed));
            if (!frame_.ready()) continue;
            auto pcm=frame_.mutable_view();
            if (mssv_pcm_adjust_volume(pcm.data(), static_cast<std::uint32_t>(pcm.size()), gain_) != 0) {
                fail();
                return {Input::failed, consumed};
            }
            std::uint32_t encoded_input = 0, packet_size = 0;
            const auto result = mssv_opus_push(encoder_.get(), pcm.data(),
                static_cast<std::uint32_t>(pcm.size()), &encoded_input, encoded_.data(),
                static_cast<std::uint32_t>(encoded_.size()), &packet_size);
            if (result != MSSV_OPUS_PACKET || encoded_input != pcm.size() ||
                packet_size == 0 || packet_size > encoded_.size() ||
                scheduler_.push({encoded_.data(), packet_size}) != AudioPacketScheduler::Push::accepted) {
                fail();
                return {Input::failed, consumed};
            }
            frame_.reset();
        }
        return {Input::accepted, consumed};
    }

    void pause() noexcept { scheduler_.pause(); }
    void resume() noexcept { if (valid()) scheduler_.resume(); }

    // End-of-input drains complete queued packets; the explicit returned
    // byte count reports a discarded incomplete terminal frame. No padding
    // or synthetic silence is silently introduced.
    [[nodiscard]] std::size_t finish() noexcept
    {
        if (!valid() || finished_) return 0;
        finished_ = true;
        return frame_.discard();
    }

    [[nodiscard]] Delivery poll(std::uint64_t now_ns, Packet& out) noexcept
    {
        if (!valid()) {
            out.size = 0;
            return {Output::failed, {AudioPacketScheduler::Action::paused}};
        }
        auto decision = scheduler_.poll(now_ns, out);
        if (finished_ && decision.action == AudioPacketScheduler::Action::wait_input) {
            decision.underrun = false;
            return {Output::drained, decision};
        }
        return {Output::scheduled, decision};
    }

    // Discard all pending PCM and encoded packets and reset codec prediction
    // for a seek/source change. Preserve pause, gain, bitrate and clock domain.
    [[nodiscard]] bool discontinuity() noexcept
    {
        scheduler_.discontinuity();
        frame_.reset();
        finished_ = false;
        failed_ = !frame_.valid() || !encoder_ || mssv_opus_reset(encoder_.get()) != MSSV_OPUS_NEED_MORE;
        return !failed_;
    }

    [[nodiscard]] bool stop() noexcept
    {
        scheduler_.pause();
        return discontinuity();
    }

private:
    void fail() noexcept
    {
        failed_ = true;
        frame_.reset();
        scheduler_.stop();
    }

    std::unique_ptr<mssv_opus_stream, decltype(&mssv_opus_destroy)> encoder_{nullptr, mssv_opus_destroy};
    AudioPacketScheduler scheduler_;
    PcmFrame frame_;
    std::array<std::uint8_t, MSSV_OPUS_PACKET_CAPACITY> encoded_{};
    float gain_ = 1.0f;
    bool finished_ = false;
    bool failed_ = false;
};
} // namespace mssv
#endif
