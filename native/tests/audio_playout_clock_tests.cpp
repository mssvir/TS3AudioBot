// Licensed under the Open Software License v. 3.0.
#include "mssv/audio_playout_clock.h"
#include "mssv/audio_packet_scheduler.h"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace mssv;
void expect(bool v, const char* message) { if (!v) throw std::runtime_error(message); }
void playback()
{
    AudioPlayoutClock clock;
    AudioPacketScheduler scheduler;
    AudioPacketScheduler::Packet packet;
    constexpr auto p = AudioPlayoutClock::packet_ns;
    static_assert(p == AudioPacketScheduler::period_ns);
    const std::array<std::uint8_t, 1> data{7};
    expect(clock.start(0, 10*p), "track start");
    scheduler.resume();
    expect(scheduler.push(data)==AudioPacketScheduler::Push::accepted, "enqueue");
    expect(scheduler.poll(0,packet).action==AudioPacketScheduler::Action::packet, "prepare packet");
    const auto waiting=clock.snapshot(2*p);
    expect(waiting && waiting->position_ns==10*p && waiting->buffered_ns==0, "backpressure does not advance");
    expect(clock.accepted(2*p), "transport acceptance");
    const auto first=clock.snapshot(2*p);
    expect(first && first->position_ns==11*p && first->buffered_ns==p, "first packet");
    expect(clock.accepted(2*p+p/2), "second accepted packet");
    const auto second=clock.snapshot(3*p);
    expect(second && second->position_ns==12*p && second->buffered_ns==p, "buffer drains against monotonic time");
    const auto drained=clock.snapshot(6*p);
    expect(drained && drained->buffered_ns==0 && drained->position_ns==12*p, "underrun not extra song time");
    expect(clock.accepted(6*p), "rebase after underrun");
    expect(clock.pause(6*p) && !clock.accepted(7*p), "paused rejects acceptance");
    const auto paused=clock.snapshot(100*p);
    expect(paused && !paused->running && paused->position_ns==13*p && paused->buffered_ns==0, "pause retains position");
    expect(clock.resume(101*p) && clock.accepted(101*p), "resume");
    const auto resumed=clock.snapshot(101*p);
    expect(resumed && resumed->position_ns==14*p && resumed->buffered_ns==p, "resume has fresh buffer");
    expect(clock.resume(101*p), "idempotent resume");
    expect(clock.snapshot(101*p)->buffered_ns==p, "resume while running retains buffer");
    expect(clock.start(102*p,3*p), "seek");
    const auto sought=clock.snapshot(102*p);
    expect(sought && sought->position_ns==3*p && sought->buffered_ns==0, "seek clears prior timeline");
    expect(!clock.start(101*p) && !clock.pause(101*p) && !clock.accepted(101*p) && !clock.snapshot(101*p), "reject backward time");
    expect(clock.snapshot(102*p)->position_ns==3*p, "backward time does not change state");
}
void accepted_count()
{
    AudioPlayoutClock clock;
    expect(clock.start(0,123)&&clock.accepted(0),"accept packet");
    expect(clock.snapshot(0)->accepted_packets==1,"count separate from arbitrary offset");
    expect(clock.pause(1)&&!clock.accepted(1)&&clock.snapshot(1)->accepted_packets==1,"paused no count");
    expect(clock.start(2,456)&&clock.snapshot(2)->accepted_packets==0,"new track count");
}
void initial_lifecycle()
{
    AudioPlayoutClock clock;
    expect(!clock.resume(100)&&!clock.pause(100)&&!clock.accepted(100),"explicit start required");
    expect(clock.start(1,7)&&clock.accepted(1),"rejected controls do not advance time domain");
    expect(clock.pause(2)&&clock.resume(3)&&clock.accepted(3),"started lifecycle resumes");
}
void bounded()
{
    AudioPlayoutClock clock;
    constexpr auto max=std::numeric_limits<std::uint64_t>::max();
    constexpr auto p=AudioPlayoutClock::packet_ns;
    expect(clock.start(0,max-p+1) && !clock.accepted(0), "position overflow rejected");
    expect(clock.snapshot(0)->position_ns==max-p+1, "overflow atomic");
    expect(clock.start(max-p+1) && !clock.accepted(max-p+1), "deadline overflow rejected");
    expect(clock.snapshot(max-p+1)->buffered_ns==0, "no invalid remote buffer");
}
}
int main()
{
    try { playback(); accepted_count(); initial_lifecycle(); bounded(); std::cout << "audio playout clock tests: ok\n"; return 0; }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
