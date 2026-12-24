#include "mssv/playback_poll_driver.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
using Player = mssv::NativePlaybackSession;
using Reactor = mssv::PlaybackReactor<Player, 2>;
using Driver = mssv::PlaybackPollDriver<Reactor>;
using Clock = std::chrono::steady_clock;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
class Sink final : public mssv::AudioPacketSink {
public:
    bool blocked = false;
    unsigned count = 0, rejected = 0;
    Result send(std::span<const std::uint8_t> packet) noexcept override
    {
        if (packet.empty() || packet.size() > 1275) return Result::failed;
        if (blocked) { ++rejected; return Result::would_block; }
        ++count;
        return Result::accepted;
    }
};
void run_pair()
{
    Player a(1, 32000), b(1, 32000);
    Sink sa, sb;
    Reactor reactor;
    Driver driver;
    sa.blocked = true;
    const char* args[] = {"-c", "head -c 3840 /dev/zero"};
    expect(a.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "first decoder");
    expect(b.start("/bin/sh", args, 2).status == MSSV_SESSION_STARTED, "second decoder");
    const auto at = reactor.attach(a, sa), bt = reactor.attach(b, sb);
    expect(at && bt, "attached");
    const auto epoch = Clock::now();
    const auto now_ns = [&] {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - epoch).count());
    };
    bool released = false;
    const auto end = epoch + std::chrono::seconds{5};
    while (Clock::now() < end) {
        expect(reactor.run_ready(now_ns()), "shared dispatch");
        const auto as = reactor.outcome(*at), bs = reactor.outcome(*bt);
        expect(as && bs && as->state != Reactor::State::failed && bs->state != Reactor::State::failed,
            "both sessions healthy");
        if (!released && as->state == Reactor::State::blocked && bs->state == Reactor::State::completed) {
            expect(sa.count == 0 && sa.rejected == 1 && sb.count == 2, "blocked sink did not stall other player");
            sa.blocked = false;
            expect(reactor.notify_writable(*at, -1), "external readiness");
            released = true;
        }
        if (as->state == Reactor::State::completed && bs->state == Reactor::State::completed) {
            expect(released && sa.count == 2 && sb.count == 2, "all packets accepted");
            expect(reactor.playout(*at)->accepted_packets==sa.count&&
                reactor.playout(*bt)->accepted_packets==sb.count,"actual process packet accounting");
            expect(reactor.detach(*at) && reactor.detach(*bt), "detached");
            expect(a.stop(100, 1000) == 0 && b.stop(100, 1000) == 0 &&
                mssv_session_active_count() == 0, "all decoders cleaned");
            expect(driver.wait(reactor, now_ns()).state == Driver::State::idle, "idle does not block");
            return;
        }
        const auto result = driver.wait(reactor, now_ns());
        expect(result.state == Driver::State::ready || result.state == Driver::State::interrupted,
            "valid poll wait");
    }
    throw std::runtime_error("shared playback test deadline");
}
void control_wake()
{
    Reactor reactor;
    Driver driver;
    int fds[2]{-1,-1};
    expect(pipe2(fds, O_CLOEXEC) == 0, "control pipe");
    struct Fds {
        int* fd;
        ~Fds() { (void)close(fd[0]); (void)close(fd[1]); }
    } owned{fds};
    const char byte = 1;
    expect(write(fds[1], &byte, 1) == 1, "control event");
    expect(driver.wait(reactor, 0, fds[0]).state == Driver::State::control, "control wake");
    Player player(1, 32000);
    Sink sink;
    const auto token = reactor.attach(player, sink);
    expect(token && driver.wait(reactor, 0, fds[0]).state == Driver::State::control,
        "immediate player does not starve control wake");
    expect(reactor.detach(*token), "detach idle fixture");
}
}
int main()
{
    try {
        control_wake();
        run_pair();
        std::cout << "mssv shared playback poll driver tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
