#include "mssv/audio_packet_scheduler.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using Scheduler = mssv::AudioPacketScheduler;
using Action = Scheduler::Action;
using Push = Scheduler::Push;
constexpr std::uint64_t ms = 1'000'000;

void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void push(Scheduler& s, std::uint8_t value)
{
    const std::array<std::uint8_t, 1> data{value};
    expect(s.push(data) == Push::accepted, "enqueue");
}

Scheduler::Poll take(Scheduler& s, Scheduler::Packet& out,
                    std::uint64_t time, std::uint8_t value)
{
    const auto r = s.poll(time, out);
    expect(r.action == Action::packet && out.size == 1 && out.bytes[0] == value, "packet order");
    return r;
}

void queue_and_pause()
{
    Scheduler s;
    Scheduler::Packet out;
    expect(s.paused(), "initial pause");
    expect(s.push({}) == Push::invalid, "empty rejected");
    const std::array<std::uint8_t, Scheduler::packet_capacity + 1> too_large{};
    expect(s.push(too_large) == Push::invalid, "oversize rejected");
    for (std::uint8_t i = 1; i <= 4; ++i) push(s, i);
    const std::array<std::uint8_t, 1> extra{5};
    expect(s.push(extra) == Push::full && s.queued() == 4, "bounded queue");
    expect(s.poll(0, out).action == Action::paused && out.size == 0, "paused queue retained");
    s.resume();
    expect(take(s, out, 0, 1).deadline_ns == 20 * ms, "initial deadline");
    expect(s.push(extra) == Push::accepted, "retry after capacity");
    expect(s.poll(19 * ms, out).action == Action::wait_deadline && out.size == 0, "not early");
    s.pause();
    expect(s.poll(100 * ms, out).action == Action::paused && s.queued() == 4, "pause retains queue");
    s.resume();
    expect(take(s, out, 100 * ms, 2).deadline_ns == 120 * ms, "resume rebases");
    s.resume();
    expect(s.poll(110 * ms, out).action == Action::wait_deadline, "resume idempotent");
    take(s, out, 120 * ms, 3);
    take(s, out, 140 * ms, 4);
    take(s, out, 160 * ms, 5);
    expect(s.queued() == 0, "wraparound order");
}

void timing_and_underrun()
{
    Scheduler s;
    Scheduler::Packet out;
    s.resume();
    expect(s.poll(0, out).action == Action::wait_input, "idle waits for input");
    for (std::uint8_t i = 1; i <= 4; ++i) push(s, i);
    expect(take(s, out, 100 * ms, 1).deadline_ns == 120 * ms, "first");
    auto r = take(s, out, 123 * ms, 2);
    expect(!r.rebased && r.deadline_ns == 140 * ms, "small jitter no drift");
    r = take(s, out, 150 * ms, 3);
    expect(r.rebased && r.deadline_ns == 170 * ms, "late wake rebases");
    expect(s.poll(150 * ms, out).action == Action::wait_deadline && out.size == 0, "no burst");
    r = take(s, out, 300 * ms, 4);
    expect(r.rebased && r.deadline_ns == 320 * ms, "long stall rebases");
    expect(s.poll(319 * ms, out).action == Action::wait_deadline, "wait until buffer deadline");
    r = s.poll(320 * ms, out);
    expect(r.action == Action::wait_input && r.underrun, "one underrun");
    r = s.poll(500 * ms, out);
    expect(r.action == Action::wait_input && !r.underrun, "no repeated underrun");
    push(s, 9);
    expect(take(s, out, 500 * ms, 9).deadline_ns == 520 * ms, "restart on input");
}

void discontinuity_and_invalid_time()
{
    Scheduler s;
    Scheduler::Packet out;
    s.resume();
    push(s, 1);
    push(s, 2);
    take(s, out, 10 * ms, 1);
    expect(s.poll(9 * ms, out).action == Action::invalid_time && s.queued() == 1 && out.size == 0, "regression rejected");
    expect(s.poll(std::numeric_limits<std::uint64_t>::max(), out).action == Action::invalid_time && s.queued() == 1, "overflow rejected");
    s.discontinuity();
    expect(s.queued() == 0 && !s.paused(), "seek clears queued packets");
    push(s, 8);
    take(s, out, 11 * ms, 8);
    push(s, 9);
    s.stop();
    expect(s.paused() && s.queued() == 0 && s.poll(12 * ms, out).action == Action::paused, "stop");
    s.resume();
    std::array<std::uint8_t, Scheduler::packet_capacity> full{};
    full.fill(0x5a);
    expect(s.push(full) == Push::accepted, "maximum packet accepted");
    expect(s.poll(13 * ms, out).action == Action::packet && out.size == full.size() && out.bytes == full, "maximum packet exact");
}

void deadline_boundary()
{
    Scheduler s;
    Scheduler::Packet out;
    constexpr auto max=std::numeric_limits<std::uint64_t>::max();
    s.resume();push(s,1);push(s,2);
    expect(take(s,out,max-Scheduler::period_ns,1).deadline_ns==max,"last representable deadline");
    expect(s.poll(max,out).action==Action::invalid_time&&out.size==0&&s.queued()==1,"overflow preserves pending packet");
    expect(s.poll(max-Scheduler::period_ns,out).action==Action::wait_deadline&&s.queued()==1,"rejected time not committed");
    s.stop();expect(s.queued()==0,"terminal reset");
}
void independent_streams_and_long_timeline()
{
    Scheduler a, b;
    Scheduler::Packet out;
    a.resume();
    b.resume();
    push(b, 77);
    for (std::uint64_t frame = 0; frame < 100'000; ++frame) {
        push(a, 42);
        const auto expected = 1'000 * ms + frame * Scheduler::period_ns;
        const auto jitter = frame % 2 == 0 ? 0 : 3 * ms;
        const auto r = take(a, out, expected + jitter, 42);
        expect(!r.rebased && r.deadline_ns == expected + Scheduler::period_ns, "long-run absolute clock no drift");
    }
    expect(b.queued() == 1, "independent stream state");
    take(b, out, 0, 77);
}
}

int main()
{
    try {
        queue_and_pause();
        timing_and_underrun();
        discontinuity_and_invalid_time();
        deadline_boundary();
        independent_streams_and_long_timeline();
        std::cout << "mssv audio packet scheduler tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
