#include "mssv/ts_retransmit.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
using Q = RetransmitQueue<2>;
void expect(bool v, const char* message) { if (!v) throw std::runtime_error(message); }
void exercise()
{
    Q q;
    const Q::Key a{Type::command, 7}, b{Type::command_low, 7};
    std::array<std::uint8_t, 4> bytes{1,2,3,4};
    expect(q.poll(0).action == Q::Action::idle, "idle");
    expect(q.insert(a, bytes, 0) == Q::Insert::accepted, "insert");
    bytes[0] = 9;
    expect(q.insert(a, bytes, 0) == Q::Insert::duplicate, "duplicate key");
    expect(q.insert(b, bytes, 0) == Q::Insert::accepted, "independent lane");
    expect(q.insert({Type::command,8}, bytes, 0) == Q::Insert::full, "bounded");
    expect(q.poll(999).action == Q::Action::wait && q.poll(999).deadline_ms == 1000, "deadline");
    auto d = q.poll(1000);
    expect(d.action == Q::Action::resend && d.key == a && d.bytes[0] == 1, "original ciphertext");
    expect(q.poll(1001).key == a, "would-block retains retry");
    expect(q.mark_sent(a, 1001), "accepted retry");
    expect(q.poll(1001).key == b && q.mark_sent(b,1001), "fair retry");
    expect(!q.acknowledge(Type::pong,7) && q.acknowledge(Type::ack_low,7) && q.count()==1, "typed ack");
    expect(!q.acknowledge(Type::ack_low,7), "duplicate ack");
    expect(q.poll(2000).action == Q::Action::wait, "retry rearmed");
    expect(q.poll(2001).action == Q::Action::resend, "retry due");
    expect(q.poll(30000).action == Q::Action::timeout, "absolute timeout");
    expect(q.poll(29999).action == Q::Action::invalid_time, "clock regression");
    expect(q.acknowledge(Type::ack,7) && q.poll(30000).action == Q::Action::idle, "released");
    q.reset();
    expect(q.insert({Type::voice,0},bytes,0) == Q::Insert::invalid, "not reliable voice");
    expect(q.insert(a,{},0) == Q::Insert::invalid, "empty");
}
void adaptive(){
    Q q(true);
    const Q::Key a{Type::command,7};
    const std::array<std::uint8_t,1> data{1};
    expect(q.insert(a,data,0)==Q::Insert::accepted && q.acknowledge(Type::ack,7,200),"first RTT");
    expect(q.current_retry_ms()==1600,"adaptive interval");
    expect(q.insert(a,data,200)==Q::Insert::accepted && q.poll(1799).action==Q::Action::wait,"adaptive wait");
    expect(q.poll(1800).action==Q::Action::resend && q.mark_sent(a,1800),"adaptive retry");
    expect(q.current_retry_ms()==1000,"legacy capped backoff");
    expect(q.acknowledge(Type::ack,7,1900) && q.current_retry_ms()==1000,"ambiguous ACK not sampled");
    q.reset();
    expect(q.current_retry_ms()==1000 && q.count()==0,"adaptive reset");
}
}
int main()
{
    try { exercise(); adaptive(); std::cout << "mssv TeamSpeak retransmission tests: ok\n"; return 0; }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
