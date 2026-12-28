#include "mssv/stream_generation.h"
#include <cassert>
#include <iostream>
using S=mssv::StreamGeneration;
int main(){
    S s;assert(!s.current(0));auto a=s.begin();assert(a&&s.phase()==S::Phase::pending);
    auto b=s.begin();assert(b&&*a!=*b);assert(!s.publish(*a));assert(!s.complete(*a,false));
    assert(s.publish(*b));assert(!s.publish(*b));assert(s.stop(*b));assert(!s.publish(*b));assert(!s.complete(*b,true));
    auto c=s.begin();assert(c&&s.publish(*c));assert(s.complete(*c,true));
    assert(!s.complete(*c,false));assert(!s.publish(*c));auto d=s.begin();assert(d&&s.complete(*d,false));assert(!s.publish(*d));
    assert(!s.stop(*c));assert(s.stop(*d));assert(s.phase()==S::Phase::idle);
    std::cout<<"NATIVE_STREAM_GENERATION_PASS\n";
}
