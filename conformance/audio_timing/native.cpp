// Licensed under the Open Software License v. 3.0.
#include "mssv/audio_playout_clock.h"
#include <iostream>
#include <stdexcept>

namespace {
void require(bool ok){if(!ok)throw std::runtime_error("native timer rejected a common-domain operation");}
using mssv::AudioPlayoutClock;
void trace(AudioPlayoutClock& c,std::uint64_t t)
{
    const auto s=c.snapshot(t);
    require(s.has_value());
    std::cout<<s->position_ns<<'\n';
}
void exercise()
{
    AudioPlayoutClock c;
    constexpr auto p=AudioPlayoutClock::packet_ns;
    require(c.start(0,123'000'000));trace(c,0);
    require(c.accepted(0));trace(c,0);
    require(c.accepted(p));trace(c,p);
    const auto at=c.snapshot(p)->position_ns;
    require(c.start(p,at));trace(c,p);
    require(c.accepted(p));trace(c,p);
    require(c.pause(2*p));trace(c,2*p);
    require(c.resume(3*p));trace(c,3*p);
    require(c.accepted(3*p));trace(c,3*p);
    require(c.start(4*p));trace(c,4*p);
    require(c.start(5*p,5'000'000'000)&&c.accepted(5*p));trace(c,5*p);
}
}
int main()
{
    try{exercise();exercise();return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
