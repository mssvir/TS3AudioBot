#include "mssv/linux_process_backend.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using mssv::process::ChildId;
using mssv::process::LinuxProcessBackend;
using mssv::process::ProcessSpec;
using mssv::process::ProcessSupervisor;
using mssv::process::SpawnAdmissionGate;
using mssv::process::StartStatus;
using mssv::process::StderrCaptureOptions;
using mssv::process::StderrSnapshot;
using mssv::process::StopCause;

void expect(const bool condition, const std::string_view message)
{
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

StderrSnapshot wait_for_complete_stderr(
    const LinuxProcessBackend& backend,
    const ChildId child_id,
    const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const auto snapshot = backend.stderr_snapshot(child_id);
        expect(snapshot.has_value(), "FFmpeg stderr capture must exist while child is tracked");
        if (snapshot->complete) {
            return *snapshot;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error("FFmpeg stderr capture did not reach EOF before timeout");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
}

class OwnedFd {
public:
    explicit OwnedFd(const int fd) : fd_(fd) {}
    ~OwnedFd() { if (fd_ >= 0) { (void)close(fd_); } }
    OwnedFd(const OwnedFd&) = delete;
    OwnedFd& operator=(const OwnedFd&) = delete;
    [[nodiscard]] int get() const { return fd_; }
    void reset() { if (fd_ >= 0) { (void)close(fd_); fd_ = -1; } }
private:
    int fd_;
};

std::vector<std::uint8_t> read_pcm(const int fd, const std::size_t limit)
{
    std::vector<std::uint8_t> output;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    std::array<std::uint8_t, 4096> chunk{};
    while (std::chrono::steady_clock::now() < deadline) {
        pollfd descriptor{fd, POLLIN, 0};
        const int ready = poll(&descriptor, 1, 50);
        if (ready < 0 && errno == EINTR) { continue; }
        expect(ready >= 0, "PCM pipe poll failed");
        if (ready == 0) { continue; }
        expect((descriptor.revents & (POLLIN | POLLHUP)) != 0, "PCM pipe error");
        const auto count = read(fd, chunk.data(), chunk.size());
        if (count < 0 && errno == EINTR) { continue; }
        expect(count >= 0, "PCM pipe read failed");
        if (count == 0) { return output; }
        expect(static_cast<std::size_t>(count) <= limit - output.size(), "PCM output exceeded test bound");
        output.insert(output.end(), chunk.begin(), chunk.begin() + count);
    }
    throw std::runtime_error("PCM pipe did not reach EOF within timeout");
}

void test_ffmpeg_redirected_pcm_roundtrip(const std::string& ffmpeg)
{
    // 256 stereo samples at 48 kHz, signed 16-bit little endian.
    std::vector<std::uint8_t> input(1024);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<std::uint8_t>(i % 251);
    }
    LinuxProcessBackend backend(ProcessSpec{
        ffmpeg,
        {"-hide_banner", "-loglevel", "error", "-f", "s16le", "-ar", "48000",
         "-ac", "2", "-i", "pipe:0", "-acodec", "pcm_s16le", "-f", "s16le", "pipe:1"},
        StderrCaptureOptions{4096, {}},
        true, true,
    });
    const auto attempt = backend.spawn();
    expect(attempt.started, "PCM roundtrip FFmpeg must start");
    OwnedFd in(backend.take_stdin_fd(attempt.child_id));
    OwnedFd out(backend.take_stdout_fd(attempt.child_id));
    expect(in.get() >= 0 && out.get() >= 0, "both PCM descriptors must be present");
    expect((fcntl(in.get(), F_GETFD) & FD_CLOEXEC) != 0, "stdin fd must be CLOEXEC");
    expect((fcntl(out.get(), F_GETFD) & FD_CLOEXEC) != 0, "stdout fd must be CLOEXEC");
    expect(backend.take_stdin_fd(attempt.child_id) == -1, "stdin ownership transfers once");
    expect(backend.take_stdout_fd(attempt.child_id) == -1, "stdout ownership transfers once");
    std::size_t offset = 0;
    while (offset < input.size()) {
        const auto count = write(in.get(), input.data() + offset, input.size() - offset);
        if (count < 0 && errno == EINTR) { continue; }
        expect(count > 0, "PCM write failed");
        offset += static_cast<std::size_t>(count);
    }
    in.reset(); // EOF must reach FFmpeg; the parent must not retain another writer.
    expect(read_pcm(out.get(), input.size()) == input, "FFmpeg must preserve PCM bytes exactly");
    expect(backend.wait_for_exit(attempt.child_id, std::chrono::seconds{2}), "PCM child must exit");
    expect(backend.reap(attempt.child_id), "PCM child must finalize");
    expect(backend.tracked_child_count() == 0, "PCM child ownership must be released");
}

void test_synthetic_ffmpeg_natural_completion(const std::string& ffmpeg)
{
    constexpr std::size_t stderr_limit = 4096;
    LinuxProcessBackend backend(ProcessSpec{
        ffmpeg,
        {
            "-hide_banner",
            "-nostdin",
            "-loglevel",
            "warning",
            "-f",
            "lavfi",
            "-i",
            "sine=frequency=1000:sample_rate=48000:duration=0.35",
            "-f",
            "null",
            "-",
        },
        StderrCaptureOptions{stderr_limit, {}},
    });

    const auto attempt = backend.spawn();
    expect(attempt.started, "synthetic FFmpeg process must start");
    expect(
        backend.wait_for_exit(attempt.child_id, std::chrono::seconds{5}),
        "synthetic FFmpeg process must exit within the bounded wait");

    const auto stderr_snapshot = wait_for_complete_stderr(
        backend,
        attempt.child_id,
        std::chrono::seconds{2});
    expect(stderr_snapshot.text.size() <= stderr_limit, "FFmpeg stderr must stay within its capture bound");
    expect(backend.reap(attempt.child_id), "completed FFmpeg process ownership must be finalized");
    expect(backend.tracked_child_count() == 0, "completed FFmpeg process must not remain tracked");
}

void test_synthetic_ffmpeg_cancellation_cleanup(const std::string& ffmpeg)
{
    LinuxProcessBackend backend(ProcessSpec{
        ffmpeg,
        {
            "-hide_banner",
            "-nostdin",
            "-loglevel",
            "warning",
            "-re",
            "-f",
            "lavfi",
            "-i",
            "sine=frequency=440:sample_rate=48000",
            "-f",
            "null",
            "-",
        },
        StderrCaptureOptions{4096, {}},
    });
    SpawnAdmissionGate gate;
    ProcessSupervisor supervisor(backend, gate, true);

    const auto start = supervisor.start();
    expect(start.status == StartStatus::started, "long-running synthetic FFmpeg process must start");

    std::this_thread::sleep_for(std::chrono::milliseconds{150});

    const auto stop = supervisor.stop(
        start.child_id,
        StopCause::cancellation,
        std::chrono::milliseconds{750},
        std::chrono::seconds{2});

    expect(stop.termination_requested, "FFmpeg cancellation must request process-group termination");
    expect(stop.cleanup_complete(), "FFmpeg cancellation must leave no tracked process group");
    expect(backend.tracked_child_count() == 0, "cancelled FFmpeg process must not remain tracked");
}

} // namespace

int main(const int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "usage: ffmpeg_process_integration_tests <ffmpeg-path>\n";
        return 2;
    }

    try {
        const std::string ffmpeg(argv[1]);
        test_synthetic_ffmpeg_natural_completion(ffmpeg);
        test_ffmpeg_redirected_pcm_roundtrip(ffmpeg);
        test_synthetic_ffmpeg_cancellation_cleanup(ffmpeg);
        std::cout << "mssv FFmpeg process integration tests: ok\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "mssv FFmpeg process integration tests: failed: " << exception.what() << '\n';
        return 1;
    }
}
