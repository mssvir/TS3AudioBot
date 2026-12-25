// Licensed under the Open Software License v. 3.0.
#include "mssv/playback_poll_driver.h"

#include <array>
#include <fcntl.h>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
void expect(bool v, const char* message)
{
    if (!v) throw std::runtime_error(message);
}
struct Pipe {
    int fd[2]{-1,-1};
    Pipe() { expect(pipe2(fd, O_CLOEXEC | O_NONBLOCK) == 0, "pipe"); }
    ~Pipe() { for (int n : fd) if (n >= 0) (void)close(n); }
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;
    void close_write() { expect(close(fd[1]) == 0, "close writer"); fd[1] = -1; }
    void signal() const { const char byte = 1; expect(write(fd[1], &byte, 1) == 1, "signal"); }
    void consume() const { char byte{}; expect(read(fd[0], &byte, 1) == 1, "consume"); }
};
struct Player {
    using Packet = mssv::NativePlaybackSession::Packet;
    using Action = mssv::NativePlaybackSession::Action;
    using Step = mssv::NativePlaybackSession::Step;
    int fd = -1;
    unsigned ticks = 0;
    bool paused = false;
    bool emit_packet = false;
    void pause() noexcept { paused = true; }
    void resume() noexcept { paused = false; }
    Step tick(std::uint64_t now, Packet& out) noexcept
    {
        ++ticks;
        out.size = 0;
        Step s{};
        if (paused) { s.action = Action::paused; return s; }
        if (emit_packet) {
            emit_packet = false; out.size = 1; out.bytes[0] = 42;
            s.action = Action::packet; s.deadline_ns = now + 20'000'000;
            return s;
        }
        s.action = Action::wait; s.read_fd = fd;
        return s;
    }
};
class Sink final : public mssv::AudioPacketSink {
public:
    bool blocked = false;
    int fd = -1;
    unsigned accepted = 0;
    Result send(std::span<const std::uint8_t> data) noexcept override
    {
        if (data.size() != 1 || data[0] != 42) return Result::failed;
        if (blocked) return Result::would_block;
        ++accepted; return Result::accepted;
    }
    int writable_fd() const noexcept override { return fd; }
};
using Reactor = mssv::PlaybackReactor<Player, 2>;
using Driver = mssv::PlaybackPollDriver<Reactor>;
void read_and_control()
{
    Pipe source, control;
    Player player; player.fd = source.fd[0];
    Sink sink; Reactor reactor; Driver driver;
    expect(driver.wait(reactor, 0).state == Driver::State::idle, "empty reactor");
    const auto t = reactor.attach(player, sink);
    expect(t && reactor.run_ready(0), "attach and read wait");
    expect(reactor.interest(*t)->read_fd == source.fd[0], "source interest");
    expect(driver.wait(reactor,0,source.fd[0]).state==Driver::State::failed &&
        !reactor.interest(*t)->immediate,"aliased control/source rejected without notification");
    source.signal(); control.signal();
    expect(driver.wait(reactor, 0, control.fd[0]).state == Driver::State::control, "control wins");
    expect(reactor.interest(*t)->immediate, "source readiness not lost");
    source.consume(); control.consume();
    expect(reactor.run_ready(1) && player.ticks == 2, "source tick");
    source.close_write();
    expect(driver.wait(reactor, 1).state == Driver::State::ready &&
           reactor.interest(*t)->immediate, "source HUP wakes reader to observe EOF");
    expect(reactor.detach(*t), "detach");
    control.close_write();
    const auto result = driver.wait(reactor, 1, control.fd[0]);
    expect(result.state == Driver::State::failed && result.error == EIO, "control HUP fails");
}
void write_and_invalid_fd()
{
    Pipe transport, source;
    Player a; a.emit_packet = true;
    Sink sa; sa.blocked = true; sa.fd = transport.fd[1];
    Player b; b.fd = source.fd[0];
    Sink sb; Reactor reactor; Driver driver;
    const auto at = reactor.attach(a, sa), bt = reactor.attach(b, sb);
    expect(at && bt && reactor.run_ready(0), "attach both");
    expect(reactor.interest(*at)->state == Reactor::State::blocked, "held packet");
    expect(close(source.fd[0]) == 0, "close borrowed fd fixture");
    source.fd[0] = -1;
    expect(driver.wait(reactor, 0).state == Driver::State::ready, "poll returns");
    expect(reactor.outcome(*bt)->state == Reactor::State::failed &&
           reactor.outcome(*bt)->error == EBADF, "invalid source fd reported");
    expect(reactor.interest(*at)->immediate, "writable transport notified");
    sa.blocked = false;
    expect(reactor.run_ready(1) && sa.accepted == 1 && a.ticks == 1, "held packet delivered once");
    expect(reactor.run_ready(2) && sa.accepted == 1, "no immediate duplicate");
    expect(reactor.playout(*at)->accepted_packets==1&&reactor.playout(*bt)->accepted_packets==0,
        "poll errors and readiness do not inflate packet count");
    expect(reactor.detach(*at) && reactor.detach(*bt), "cleanup");
}
}
int main()
{
    try {
        read_and_control();
        write_and_invalid_fd();
        std::cout << "mssv standalone playback poll readiness tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
