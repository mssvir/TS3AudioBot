#include "mssv/ts_packet.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void wire_vectors()
{
    std::array<std::uint8_t, 16> raw{1,2,3,4,5,6,7,8,0x12,0x34,0xab,0xcd,0x62,0x11,0x22,0x33};
    const auto view = parse_datagram(Direction::client_to_server, raw);
    expect(view && view->header.packet_id == 0x1234 && view->header.client_id == 0xabcd &&
        view->header.type == Type::command && view->header.has(Flag::compressed) &&
        view->header.has(Flag::new_protocol) && !view->header.has(Flag::unencrypted), "C2S header");
    expect(view->mac.size() == 8 && view->associated_header.size() == 5 && view->payload.size() == 3 &&
        view->payload[0] == 0x11, "C2S boundaries");
    std::array<std::uint8_t, 7> encoded{};
    encoded.fill(0x5a);
    expect(encode_header(Direction::client_to_server, view->header, std::span{encoded}.subspan(1,5)), "encode");
    expect(std::equal(raw.begin()+8, raw.begin()+13, encoded.begin()+1) &&
        encoded.front() == 0x5a && encoded.back() == 0x5a, "exact bytes and canaries");
    const std::array<std::uint8_t, 13> inbound{0,0,0,0,0,0,0,0,0xfe,0xdc,0x87,0x12,0x34};
    const auto ack = parse_datagram(Direction::server_to_client, inbound);
    expect(ack && ack->header.packet_id == 0xfedc && ack->header.client_id == 0 &&
        ack->header.type == Type::ack_low && ack->header.has(Flag::unencrypted) &&
        decode_ack(ack->payload) == 0x1234, "S2C ACK layout");
    expect(encode_ack(0x1234) == std::array<std::uint8_t,2>{0x12,0x34}, "ACK wire order");
    expect(!decode_ack(ack->payload.first(1)), "short ACK");
}
void reject_and_roundtrip()
{
    std::array<std::uint8_t, receive_buffer_limit+1> raw{};
    for (auto direction : {Direction::server_to_client, Direction::client_to_server}) {
        const auto size = header_size(direction);
        for (std::size_t n=0; n<mac_size+size; ++n)
            expect(!parse_datagram(direction, std::span{raw}.first(n)), "short header");
        expect(!parse_datagram(direction, raw), "oversize datagram");
        for (unsigned type=0; type<type_count; ++type) {
            for (unsigned flags=0; flags<256; flags+=16) {
                const Header h{0xffff, static_cast<std::uint16_t>(direction == Direction::client_to_server ? 42 : 0),
                    static_cast<Type>(type), static_cast<std::uint8_t>(flags)};
                expect(encode_header(direction,h,std::span{raw}.subspan(mac_size,size)), "all type flags encode");
                const auto p = parse_datagram(direction,std::span{raw}.first(mac_size+size));
                expect(p && p->header.packet_id == h.packet_id && p->header.client_id == h.client_id &&
                    p->header.type == h.type && p->header.flags == h.flags && p->payload.empty(), "roundtrip");
            }
        }
        raw[mac_size+size-1] = 0x0f;
        expect(!parse_datagram(direction,std::span{raw}.first(mac_size+size)), "unknown packet type");
    }
    std::array<std::uint8_t,5> target{1,2,3,4,5};
    const auto original = target;
    expect(!encode_header(Direction::client_to_server,{1,2,Type::voice,1},target) &&
        target == original, "invalid low flag bits untouched");
    expect(!encode_header(Direction::server_to_client,{1,2,Type::voice,0},target) &&
        target == original, "S2C client field rejected");
    const auto invalid = static_cast<Direction>(99);
    expect(!encode_header(invalid,{1,2,Type::voice,0},target) && target==original,
        "invalid direction cannot partially encode a header");
    const std::array<std::uint8_t,13> valid_shape{};
    expect(parse_datagram(Direction::client_to_server,valid_shape).has_value() &&
        !parse_datagram(invalid,valid_shape), "invalid direction cannot parse valid-shaped wire");
}
void outgoing_sequences()
{
    OutgoingSequences seq;
    expect(seq.skip_legacy_client_init() && !seq.skip_legacy_client_init(), "client command skip");
    expect(seq.take(Type::command)->id == 1 && seq.take(Type::command_low)->id == 0, "independent command lanes");
    for (unsigned i=0; i<65536; ++i) {
        const auto v = seq.take(Type::voice);
        expect(v && v->id == i && v->generation == 0, "full generation");
    }
    const auto next = seq.take(Type::voice);
    expect(next && next->id == 0 && next->generation == 1, "16 bit rollover");
    expect(seq.take(Type::ping)->id == 0 && seq.take(Type::init1)->id == 101 &&
        seq.take(Type::init1)->generation == 0 && !seq.take(static_cast<Type>(9)), "special init and invalid type");
    seq.reset();
    expect(seq.take(Type::voice)->generation == 0 && seq.take(Type::command)->id == 0, "reset");
}
}
int main()
{
    try {
        wire_vectors();
        reject_and_roundtrip();
        outgoing_sequences();
        std::cout << "mssv TeamSpeak packet layout tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
