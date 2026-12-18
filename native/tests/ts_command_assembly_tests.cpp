#include "mssv/ts_command_assembly.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
using A = CommandAssembly;
void expect(bool v, const char* message) { if (!v) throw std::runtime_error(message); }
Header h(std::uint16_t id, std::uint8_t flags = 0) { return {id,0,Type::command,flags}; }
void fragmented()
{
    A a(Type::command);
    std::array<std::uint8_t,2> x{1,2}, y{3,4}, z{5,6};
    std::array<std::uint8_t,6> out{};
    expect(!a.actionable()&&a.insert(h(2,0x10),0,z).ack&&!a.actionable()&&
        a.take(out).state==A::Output::wait,"end first");
    expect(a.insert(h(0,0x50),0,x).state==A::Input::accepted,"first compressed");
    expect(!a.actionable()&&a.take(out).state==A::Output::wait,"hole");
    expect(a.insert(h(1),1,y).state==A::Input::invalid,"wrong generation");
    expect(a.insert(h(1),0,y).ack&&a.actionable(),"middle");
    expect(a.insert(h(1),0,z).state==A::Input::duplicate,"duplicate");
    auto m=a.take(std::span{out}.first(5));
    expect(m.state==A::Output::insufficient_space && m.size==6 && a.occupied()==3,"atomic small buffer");
    m=a.take(out);
    expect(m.state==A::Output::ready && m.compressed && m.header.flags==0x50 &&
        m.header.packet_id==0 && m.generation==0 && out==std::array<std::uint8_t,6>{1,2,3,4,5,6},"joined");
    expect(a.occupied()==0&&!a.actionable()&&a.window().base()==3,"drained");
    expect(a.insert(h(1),0,y).state==A::Input::old,"old ACK");
    expect(a.insert(h(3),0,x).ack && a.take(out).size==2,"standalone command");
    expect(!a.insert({4,0,Type::command_low,0},0,x).ack,"wrong lane");
    const auto untrusted=a.insert(h(4,0x80),0,x);
    expect(untrusted.state==A::Input::invalid&&!untrusted.ack&&a.occupied()==0&&
        a.window().base()==4,"cleartext command cannot change assembly or request ACK");
}
void bounded()
{
    A a(Type::command);
    const std::array<std::uint8_t,1> x{7};
    std::array<std::uint8_t,128> out{};
    for (unsigned i=0;i<128;++i)
        expect(a.insert(h(static_cast<std::uint16_t>(i), i==0?0x10:0),0,x).ack,"fill");
    expect(a.actionable()&&a.take(out).state==A::Output::failed&&a.occupied()==128,
        "missing end bounded failure");
    expect(!a.insert(h(128,0x10),0,x).ack,"outside");
    a.reset();
    expect(a.take(out).state==A::Output::wait && a.window().base()==0,"reset");
    for (unsigned i=0;i<65535;++i) {
        expect(a.insert(h(static_cast<std::uint16_t>(i)),0,x).ack &&
            a.take(out).state==A::Output::ready,"advance");
    }
    expect(a.insert(h(0,0x10),1,x).ack && a.insert(h(65535,0x10),0,x).ack,"wrap");
    auto m=a.take(out);
    expect(m.state==A::Output::ready && m.size==2 && a.window().generation()==1 &&
        a.window().base()==1,"wrapped assembly");
}
}
int main()
{
    try { fragmented(); bounded(); std::cout<<"mssv command assembly tests: ok\n"; return 0; }
    catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
