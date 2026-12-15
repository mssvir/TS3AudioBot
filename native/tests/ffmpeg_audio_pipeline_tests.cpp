#include "mssv/pcm_fd_pump.h"
#include "mssv/process_session.h"
#include <opus.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>

namespace {
using Clock = std::chrono::steady_clock;
using Pipeline = mssv::NativeAudioPipeline;
using Scheduler = mssv::AudioPacketScheduler;
using Pump = mssv::PcmFdPump;
using Session = std::unique_ptr<mssv_process_session, decltype(&mssv_session_destroy)>;
using Decoder = std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)>;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void pump_pipe()
{
    int fds[2]{-1,-1};
    expect(pipe2(fds, O_CLOEXEC) == 0, "test pipe");
    // On assertion failure, ownership of the writer is released by RAII.
    struct Writer {
        int fd;
        ~Writer() { if (fd >= 0) (void)close(fd); }
        void finish() { (void)close(fd); fd = -1; }
    } writer{fds[1]};
    Pump pump(fds[0]);
    Pipeline pipeline(1, 32000);
    expect(pump.valid() && pipeline.valid(), "pipe and pipeline valid");
    expect(pump.pump(pipeline).state == Pump::State::wait_readable, "empty pipe never blocks");
    std::array<std::uint8_t, 1921> bytes{};
    expect(write(writer.fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size()), "write");
    auto step = pump.pump(pipeline);
    expect(step.state == Pump::State::progress && step.consumed == bytes.size(), "odd tail consumed");
    writer.finish();
    step = pump.pump(pipeline);
    expect(step.state == Pump::State::end && step.discarded_tail == 1 && pump.fd() == -1, "EOF and tail");
    expect(pump.pump(pipeline).state == Pump::State::end, "idempotent EOF");
    Pipeline::Packet out;
    pipeline.resume();
    expect(pipeline.poll(0, out).schedule.action == Scheduler::Action::packet, "complete frame survives EOF");
    expect(pipeline.poll(Scheduler::period_ns, out).status == Pipeline::Output::drained, "drain");
    Pump invalid(-1);
    expect(invalid.pump(pipeline).state == Pump::State::failed, "invalid fd");
}

void deterministic_backpressure()
{
    int fds[2]{-1,-1};
    expect(pipe2(fds, O_CLOEXEC) == 0, "backpressure pipe");
    struct Writer {
        int fd;
        ~Writer() { if (fd >= 0) (void)close(fd); }
        void finish() { (void)close(fd); fd = -1; }
    } writer{fds[1]};
    Pump pump(fds[0]);
    Pipeline pipeline(1, 32000);
    std::array<std::uint8_t, 4096> input{};
    auto feed = [&](std::size_t n) {
        expect(write(writer.fd, input.data(), n) == static_cast<ssize_t>(n), "bounded test write");
        return pump.pump(pipeline);
    };
    expect(feed(3840).consumed == 3840 && pipeline.queued() == 2, "first two frames");
    expect(feed(1920).consumed == 1920 && pipeline.queued() == 3, "third frame");
    auto step = feed(4096);
    expect(step.state == Pump::State::backpressure && step.consumed == 1920
        && pipeline.queued() == 4, "suffix retained at capacity");
    expect(pump.pump(pipeline).consumed == 0, "no consumption at capacity");
    pipeline.resume();
    Pipeline::Packet packet;
    expect(pipeline.poll(0, packet).schedule.action == Scheduler::Action::packet, "free slot");
    step = pump.pump(pipeline);
    expect(step.state == Pump::State::backpressure && step.consumed == 1920, "retry retained suffix");
    expect(pipeline.poll(Scheduler::period_ns, packet).schedule.action == Scheduler::Action::packet, "free second slot");
    step = pump.pump(pipeline);
    expect(step.state == Pump::State::progress && step.consumed == 256, "remaining suffix consumed once");
    writer.finish();
    step = pump.pump(pipeline);
    expect(step.state == Pump::State::end && step.discarded_tail == 256, "tail reported once");
    for (std::uint64_t frame = 2; frame < 5; ++frame)
        expect(pipeline.poll(frame * Scheduler::period_ns, packet).schedule.action == Scheduler::Action::packet,
            "remaining queued frames");
    expect(pipeline.poll(5 * Scheduler::period_ns, packet).status == Pipeline::Output::drained,
        "five complete frames drained");
}

void synthetic_ffmpeg(const char* executable)
{
    const char* args[] = {"-hide_banner", "-nostdin", "-loglevel", "error",
        "-filter_threads", "1", "-threads", "1", "-f", "lavfi", "-i",
        "sine=frequency=440:sample_rate=48000:duration=0.4",
        "-ac", "2", "-ar", "48000", "-threads", "1",
        "-acodec", "pcm_s16le", "-f", "s16le", "pipe:1"};
    mssv_process_session* raw = nullptr;
    expect(mssv_session_open(executable, args, static_cast<std::uint32_t>(std::size(args)),
        &raw, nullptr, nullptr) == MSSV_SESSION_STARTED && raw, "native FFmpeg starts");
    Session session(raw, mssv_session_destroy);
    const int stdin_fd = mssv_session_take_stdin(raw);
    if (stdin_fd >= 0) (void)close(stdin_fd);
    Pump pump(mssv_session_take_stdout(raw));
    Pipeline pipeline(2, 64000);
    expect(pump.valid() && pipeline.valid(), "native decode pipeline");
    int error = OPUS_OK;
    Decoder decoder(opus_decoder_create(48000, 2, &error), opus_decoder_destroy);
    expect(decoder && error == OPUS_OK, "Opus decoder");
    std::array<opus_int16, 1920> decoded{};
    Pipeline::Packet packet;
    const auto epoch = Clock::now();
    const auto wall_deadline = epoch + std::chrono::seconds{10};
    std::size_t packets = 0, consumed = 0;
    bool ended = false, drained = false;
    std::uint64_t prior_deadline = 0;
    pipeline.resume();

    while (Clock::now() < wall_deadline) {
        const auto now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - epoch).count());
        const auto delivery = pipeline.poll(now, packet);
        expect(delivery.status != Pipeline::Output::failed &&
            delivery.schedule.action != Scheduler::Action::invalid_time, "valid scheduling");
        if (delivery.status == Pipeline::Output::drained) { drained = true; break; }
        if (delivery.schedule.action == Scheduler::Action::packet) {
            expect(prior_deadline == 0 || now >= prior_deadline, "no early packet");
            prior_deadline = delivery.schedule.deadline_ns;
            expect(opus_decode(decoder.get(), packet.bytes.data(), static_cast<opus_int32>(packet.size),
                decoded.data(), 960, 0) == 960, "actual decodable 20 ms packet");
            ++packets;
            expect(packets <= 20, "bounded packets");
        }
        if (!ended) {
            const auto step = pump.pump(pipeline);
            consumed += step.consumed;
            expect(consumed <= 20u * 3840u && step.state != Pump::State::failed, "bounded PCM read");
            if (step.state == Pump::State::progress) continue;
            if (step.state == Pump::State::end) {
                expect(step.discarded_tail == 0, "complete synthetic frames");
                ended = true;
                continue;
            }
            if (step.state == Pump::State::backpressure && step.consumed != 0) continue;
            if (step.state == Pump::State::wait_readable) {
                int wait_ms = 25;
                if (prior_deadline > now) wait_ms = static_cast<int>(
                    std::min<std::uint64_t>(25, (prior_deadline - now + 999999) / 1000000));
                pollfd fd{pump.fd(), POLLIN, 0};
                const int ready = poll(&fd, 1, wait_ms);
                expect(ready >= 0 || errno == EINTR, "readable wait");
                continue;
            }
        }
        // No read interest under backpressure or EOF. Sleep until a known
        // packet deadline, never spin; this is a single-stream test driver.
        if (prior_deadline > now)
            std::this_thread::sleep_until(epoch + std::chrono::nanoseconds(prior_deadline));
        else
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    expect(ended && drained && packets == 20 && consumed == 76800,
        "exact full stream");
    const auto reap_deadline = Clock::now() + std::chrono::seconds{2};
    while (Clock::now() < reap_deadline && mssv_session_poll_exit(raw) == 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    expect(mssv_session_poll_exit(raw) == 1 && mssv_session_stop(raw, 0, 0) == 0,
        "FFmpeg process reaped");
    expect(mssv_session_active_count() == 0, "no session reservation leak");
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    try {
        pump_pipe();
        deterministic_backpressure();
        synthetic_ffmpeg(argv[1]);
        std::cout << "mssv FFmpeg to scheduled Opus integration: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
