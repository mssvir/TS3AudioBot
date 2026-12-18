#include "mssv/playback_reactor.h"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
struct FakePlayer {
    using Packet = mssv::NativePlaybackSession::Packet;
    using Action = mssv::NativePlaybackSession::Action;
    using Step = mssv::NativePlaybackSession::Step;
    unsigned ticks = 0;
    unsigned packets = 2;
    bool paused = false;
    bool wait_read = false;
    void pause() noexcept { paused = true; }
    void resume() noexcept { paused = false; }
    Step tick(std::uint64_t now, Packet& out) noexcept
    {
        ++ticks;
        out.size = 0;
        Step s{};
        if (paused) { s.action = Action::paused; return s; }
        if (wait_read) { s.action = Action::wait; s.read_fd = 17; return s; }
        if (packets == 0) { s.action = Action::completed; return s; }
        out.size = 1;
        out.bytes[0] = static_cast<std::uint8_t>(3 - packets--);
        s.action = Action::packet;
        s.deadline_ns = now + 20'000'000;
        return s;
    }
};
class Sink final : public mssv::AudioPacketSink {
public:
    Result result = Result::accepted;
    int fd = -1;
    unsigned calls = 0, accepted = 0;
    std::array<std::uint8_t, 4> delivered{};
    Result send(std::span<const std::uint8_t> packet) noexcept override
    {
        ++calls;
        if (result == Result::accepted && packet.size() == 1 && accepted < delivered.size())
            delivered[accepted++] = packet[0];
        return result;
    }
    int writable_fd() const noexcept override { return fd; }
};
using Reactor = mssv::PlaybackReactor<FakePlayer, 2>;
using State = Reactor::State;

void fair_dispatch()
{
    Reactor r;
    FakePlayer a, b, c;
    Sink sa, sb, sc;
    sa.result = Sink::Result::would_block;
    sa.fd = 42;
    const auto at = r.attach(a, sa), bt = r.attach(b, sb);
    expect(at && bt && !r.attach(a, sc) && !r.attach(c, sc), "bounded unique attachment");
    expect(r.run_ready(0), "initial pass");
    expect(a.ticks == 1 && b.ticks == 1 && sa.calls == 1 && sb.accepted == 1, "both dispatched");
    expect(r.interest(*at)->state == State::blocked && r.interest(*at)->write_fd == 42 &&
        r.interest(*at)->read_fd == -1, "blocked interest");
    expect(r.run_ready(1) && a.ticks == 1 && sa.calls == 1 && b.ticks == 1, "no busy polling");
    expect(!r.notify_writable(*at, 43), "wrong fd rejected");
    expect(r.run_ready(20'000'000) && sb.accepted == 2 && a.ticks == 1, "other stream progresses");
    expect(r.notify_writable(*at, 42) && r.run_ready(20'000'001), "explicit readiness");
    expect(sa.calls == 2 && sa.accepted == 0 && a.ticks == 1, "same held packet retried");
    expect(r.interest(*at)->deadline_ns == Reactor::transport_timeout_ns, "retry cannot extend timeout");
    expect(r.pause(*at) && r.run_ready(40'000'000) && sa.calls == 2 &&
        r.outcome(*bt)->state == State::completed, "pause retains packet");
    sa.result = Sink::Result::accepted;
    expect(r.resume(*at) && r.run_ready(40'000'001), "resume retry");
    expect(sa.accepted == 1 && sa.delivered[0] == 1 && a.ticks == 1, "exact held packet accepted once");
    expect(r.run_ready(40'000'002) && sa.accepted == 1, "no immediate catch-up burst");
    expect(r.run_ready(60'000'001) && sa.accepted == 2 && sa.delivered[1] == 2, "next packet ordered");
    expect(r.run_ready(80'000'001) && r.outcome(*at)->state == State::completed, "completion");
    expect(r.detach(*at), "detach");
    const auto ct = r.attach(c, sc);
    expect(ct && ct->slot == at->slot && ct->generation != at->generation &&
        !r.notify_writable(*at, 42) && !r.detach(*at), "stale token rejected");
    expect(!r.run_ready(80'000'000), "clock regression rejected");
}
void selective_owner_dispatch()
{
    Reactor r;
    FakePlayer a,b,c;
    Sink sa,sb,sc;
    sa.result=Sink::Result::would_block;
    const auto at=r.attach(a,sa),bt=r.attach(b,sb);
    expect(at&&bt&&r.run_ready(0),"selective initial pass");
    sa.result=Sink::Result::accepted;
    expect(r.notify_writable(*at,-1),"held packet ready");
    const auto only_b=[&](Reactor::Token t) noexcept {return t==*bt;};
    expect(r.run_ready_if(20'000'000,only_b)&&sa.calls==1&&sb.accepted==2,
        "eligible player progresses while other held packet remains deferred");
    expect(r.run_ready_if(40'000'000,only_b)&&sa.calls==1&&
        r.outcome(*bt)->state==State::completed,"deferred player not retried");
    expect(r.run_ready_if(40'000'001,[&](Reactor::Token t) noexcept {return t==*at;})&&
        sa.accepted==1&&sa.delivered[0]==1,"held packet resumes exactly once");
    expect(r.detach(*at),"selective detach");
    const auto ct=r.attach(c,sc);
    expect(ct&&ct->slot==at->slot&&ct->generation!=at->generation,"selective slot reuse");
    expect(r.run_ready_if(40'000'002,[&](Reactor::Token t) noexcept {return t==*at;})&&
        c.ticks==0,"old generation cannot select replacement");
    expect(r.run_ready(40'000'003)&&c.ticks==1,"ordinary dispatch remains available");
    expect(r.detach(*ct)&&r.detach(*bt),"selective cleanup");
}
void readiness_and_timeout()
{
    Reactor r;
    FakePlayer a, b;
    Sink sa, sb;
    a.wait_read = true;
    sb.result = Sink::Result::would_block;
    const auto at = r.attach(a, sa), bt = r.attach(b, sb);
    expect(at && bt && r.run_ready(0), "start");
    expect(r.interest(*at)->read_fd == 17 && !r.interest(*at)->immediate, "read interest");
    expect(!r.notify_readable(*at, 18) && r.run_ready(10) && a.ticks == 1, "wrong readiness ignored");
    a.wait_read = false;
    expect(r.notify_readable(*at, 17) && r.run_ready(11) && sa.accepted == 1, "read readiness");
    expect(r.notify_writable(*bt, -1) && r.run_ready(12) && b.ticks == 1, "external writable");
    expect(r.run_ready(Reactor::transport_timeout_ns) &&
        r.outcome(*bt)->state == State::failed && r.outcome(*bt)->error == ETIMEDOUT &&
        b.paused && b.ticks == 1, "bounded blocked transport");
    expect(!r.notify_writable(*bt, -1) && !r.resume(*bt), "failure stable");
}
}
int main()
{
    try {
        fair_dispatch();
        selective_owner_dispatch();
        readiness_and_timeout();
        std::cout << "mssv playback reactor tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
