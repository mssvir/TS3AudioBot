// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_FD_PUMP_H
#define MSSV_PCM_FD_PUMP_H

#include "mssv/native_audio_pipeline.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <unistd.h>

namespace mssv {
// Linux adapter for the owned stdout descriptor transferred from
// mssv_session_take_stdout. One owner, one bounded nonblocking read per
// call, no worker or sleep. The owner schedules readable-fd and deadline
// events; it must stop/reap the decoder process separately.
class PcmFdPump final {
public:
    enum class State { progress, wait_readable, backpressure, end, failed };
    struct Step {
        State state;
        std::size_t consumed = 0;
        std::size_t discarded_tail = 0;
        int error = 0;
    };

    explicit PcmFdPump(int owned_fd) noexcept : fd_(owned_fd)
    {
        if (fd_ < 0) { error_ = EBADF; return; }
        const int flags = fcntl(fd_, F_GETFL);
        if (flags < 0 || fcntl(fd_, F_SETFL, flags | O_NONBLOCK) < 0) {
            error_ = errno;
            close_fd();
        }
    }

    ~PcmFdPump() { close_fd(); }
    PcmFdPump(const PcmFdPump&) = delete;
    PcmFdPump& operator=(const PcmFdPump&) = delete;
    PcmFdPump(PcmFdPump&&) = delete;
    PcmFdPump& operator=(PcmFdPump&&) = delete;

    [[nodiscard]] int fd() const noexcept { return fd_; }
    [[nodiscard]] bool valid() const noexcept { return fd_ >= 0 && error_ == 0; }

    [[nodiscard]] Step pump(NativeAudioPipeline& pipeline) noexcept
    {
        if (error_ != 0) return {State::failed, 0, 0, error_};
        if (ended_) return {State::end};
        if (!pipeline.valid()) return fail(EIO);
        if (pipeline.queued() == AudioPacketScheduler::queue_capacity)
            return {State::backpressure};

        if (offset_ == size_) {
            offset_ = size_ = 0;
            const auto count = read(fd_, buffer_.data(), buffer_.size());
            if (count < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                    return {State::wait_readable};
                return fail(errno);
            }
            if (count == 0) {
                ended_ = true;
                close_fd();
                return {State::end, 0, pipeline.finish()};
            }
            size_ = static_cast<std::size_t>(count);
        }

        const auto result = pipeline.push({buffer_.data() + offset_, size_ - offset_});
        offset_ += result.consumed;
        if (result.status == NativeAudioPipeline::Input::accepted)
            return {State::progress, result.consumed};
        if (result.status == NativeAudioPipeline::Input::backpressure)
            return {State::backpressure, result.consumed};
        // An already-finished pipeline or codec failure is a lifecycle
        // error. The owner must report failure and clean up the child.
        return fail(EIO, result.consumed);
    }

private:
    void close_fd() noexcept
    {
        if (fd_ >= 0) { (void)close(fd_); fd_ = -1; }
    }

    [[nodiscard]] Step fail(int error, std::size_t consumed = 0) noexcept
    {
        error_ = error;
        close_fd();
        return {State::failed, consumed, 0, error_};
    }

    int fd_;
    int error_ = 0;
    bool ended_ = false;
    std::array<std::uint8_t, 4096> buffer_{};
    std::size_t offset_ = 0;
    std::size_t size_ = 0;
};
} // namespace mssv
#endif
