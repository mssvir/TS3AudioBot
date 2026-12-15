#include "mssv/ts_receive_window.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace mssv::ts;
void expect(bool v, const char* message) { if (!v) throw std::runtime_error(message); }
using Queue = CommandReceiveQueue<unsigned>;
using Status = Queue::Status;

void reorder()
{
    Queue q;
    unsigned out = 0;
    expect(q.insert(2, 42) == Status::accepted && q.count() == 3 && q.occupied() == 1, "hole");
    expect(!q.pop(out) && q.peek(2) && *q.peek(2) == 42, "wait missing prefix");
    expect(q.insert(2, 99) == Status::duplicate && *q.peek(2) == 42, "no overwrite");
    expect(q.insert(128, 99) == Status::outside && !Queue::should_ack(Status::outside), "window bound");
    expect(q.insert(0, 40) == Status::accepted && q.pop(out) && out == 40, "first");
    expect(q.classify(0) == Status::old && Queue::should_ack(Status::old), "old ACK");
    expect(q.insert(1, 41) == Status::accepted && q.pop(out) && out == 41 &&
        q.pop(out) && out == 42 && q.count() == 0 && q.occupied() == 0, "ordered drain");
    expect(Queue::should_ack(Status::accepted) && Queue::should_ack(Status::duplicate), "ack decisions");
}
void rollover()
{
    Queue q;
    unsigned out = 0;
    for (unsigned i = 0; i < 65530; ++i)
        expect(q.insert(static_cast<std::uint16_t>(i), i) == Status::accepted &&
            q.pop(out) && out == i, "pre-wrap");
    expect(q.window().candidate_generation(0) == 1 && q.window().mapped_index(0) == 6, "next generation");
    for (unsigned i = 65540; i-- > 65530;)
        expect(q.insert(static_cast<std::uint16_t>(i), i) == Status::accepted, "reverse order wrap");
    for (unsigned i = 65530; i < 65540; ++i)
        expect(q.pop(out) && out == i, "exact wrapped order");
    expect(q.window().base() == 4 && q.window().generation() == 1, "generation increment");
    // Match old RingQueue classification, not a generic modular replay window.
    expect(q.classify(65535) == Status::outside && q.classify(3) == Status::old, "legacy classification");
    q.reset();
    expect(q.window().base() == 0 && q.window().generation() == 0 && q.count() == 0, "reset");
}
void voice()
{
    ReceiveWindow<32768> w;
    expect(w.accept_legacy_voice(100) && w.base() == 101 && !w.accept_legacy_voice(100), "voice advance");
    expect(w.advance(65430) && w.base() == 65531, "near wrap");
    expect(w.candidate_generation(0) == 1 && w.in_window(0), "wrapped voice candidate");
    expect(w.accept_legacy_voice(0) && w.base() == 65531, "document legacy wrapped drag behavior");
    expect(w.accept_legacy_voice(65535) && w.base() == 0 && w.generation() == 1, "normal wrap");
    expect(w.accept_legacy_voice(0) && w.base() == 1, "next generation");
    expect(!w.advance(65537), "bounded advance");
}
}
int main()
{
    try {
        reorder(); rollover(); voice();
        std::cout << "mssv TeamSpeak receive window tests: ok\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
