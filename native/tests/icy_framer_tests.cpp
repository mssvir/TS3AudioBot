#include "mssv/icy_framer.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>
using mssv::IcyFramer;
int main() {
    const auto accept = [](auto) { return true; };
    // Every split of one fixture, including fragmented metadata.
    std::vector<std::uint8_t> wire{1,2,3,4,1};
    wire.insert(wire.end(), {'t','i','t','l','e'});
    wire.resize(21,0);
    wire.insert(wire.end(), {5,6,7,8,0});
    for (std::size_t split=0; split<=wire.size(); ++split) {
        IcyFramer f(4); std::vector<std::uint8_t> audio; std::string meta;
        auto a=[&](auto s){audio.insert(audio.end(),s.begin(),s.end());return true;};
        auto m=[&](auto s){meta.assign(s.begin(),s.end());return true;};
        auto s=std::span<const std::uint8_t>(wire);
        assert(f.feed(s.first(split),a,m)); assert(f.feed(s.subspan(split),a,m)); assert(f.finish());
        assert((audio==std::vector<std::uint8_t>{1,2,3,4,5,6,7,8}) && meta=="title");
    }
    // EOF is clean only at complete ICY frame boundaries.
    for(std::size_t n=0;n<=wire.size();++n){
        IcyFramer f(4);assert(f.feed(std::span<const std::uint8_t>(wire).first(n),accept,accept));
        assert(f.finish()==(n==0||n==21||n==26));
    }
    // Maximum length, and byte-by-byte fragmentation.
    IcyFramer max(1); std::vector<std::uint8_t> longwire{42,255};
    longwire.resize(4082,7); std::size_t seen=0;
    for(auto byte:longwire) assert(max.feed(std::span<const std::uint8_t>(&byte,1),accept,[&](auto s){seen=s.size();return true;}));
    assert(seen==4080 && max.finish());
    IcyFramer fault(4);
    assert(!fault.feed(wire,[](auto){return false;},accept));assert(!fault.feed(wire,accept,accept));
    IcyFramer rejected(4);assert(!rejected.feed(wire,accept,[](auto){return false;}));
    IcyFramer bad(0);assert(!bad.feed(wire,accept,accept));
    std::cout<<"NATIVE_ICY_FRAMER_PASS\n";
}
