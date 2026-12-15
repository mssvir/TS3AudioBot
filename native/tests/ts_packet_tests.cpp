#include "mssv/ts_packet.h"
#include "mssv/ts_voice_payload.h"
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
void voice_payloads()
{
    const std::array<std::uint8_t,2> audio{0xaa,0xbb};
    std::array<std::uint8_t,whisper_payload_limit+1> out{};
    out.fill(0x5a);
    const auto n=build_voice_payload(0x1234,VoiceCodec::opus_music,audio,out);
    const std::array<std::uint8_t,5> voice{0x12,0x34,5,0xaa,0xbb};
    expect(n==voice.size()&&std::equal(voice.begin(),voice.end(),out.begin())&&out[*n]==0x5a,
        "normal voice exact bytes");
    const std::array<std::uint64_t,1> channels{0x0102030405060708ULL};
    const std::array<std::uint16_t,2> clients{0x1122,0x3344};
    const auto m=build_whisper_payload(0xabcd,VoiceCodec::opus_voice,channels,clients,audio,out);
    const std::array<std::uint8_t,19> whisper{
        0xab,0xcd,4,1,2,1,2,3,4,5,6,7,8,0x11,0x22,0x33,0x44,0xaa,0xbb};
    expect(m==whisper.size()&&std::equal(whisper.begin(),whisper.end(),out.begin())&&out[*m]==0x5a,
        "targeted whisper exact bytes");
    const auto g=build_group_whisper_payload(0,VoiceCodec::opus_music,WhisperGroupType::channel_group,
        WhisperGroupTarget::subchannels,channels[0],audio,out);
    const std::array<std::uint8_t,15> group{0,0,5,1,6,1,2,3,4,5,6,7,8,0xaa,0xbb};
    expect(g==group.size()&&std::equal(group.begin(),group.end(),out.begin()),"group whisper exact bytes");
    out.fill(0x5a);const auto canary=out;
    expect(!build_voice_payload(0,static_cast<VoiceCodec>(127),audio,out)&&out==canary,"raw rejected");
    expect(!build_voice_payload(0,VoiceCodec::opus_voice,{},out)&&out==canary,"empty audio");
    expect(!build_voice_payload(0,VoiceCodec::opus_voice,audio,std::span{out}.first(4))&&out==canary,
        "short voice output");
    std::array<std::uint64_t,256> many{};
    expect(!build_whisper_payload(0,VoiceCodec::opus_voice,many,clients,audio,out)&&out==canary,"count overflow");
    expect(!build_whisper_payload(0,VoiceCodec::opus_voice,{},{},audio,out)&&out==canary,"no targets");
    expect(!build_group_whisper_payload(0,VoiceCodec::opus_voice,static_cast<WhisperGroupType>(4),
        WhisperGroupTarget::all_channels,0,audio,out)&&out==canary,"invalid group type");
    expect(!build_group_whisper_payload(0,VoiceCodec::opus_voice,WhisperGroupType::all_clients,
        static_cast<WhisperGroupTarget>(7),0,audio,out)&&out==canary,"invalid group target");
    std::array<std::uint8_t,whisper_payload_limit> large{};
    expect(build_voice_payload(0xffff,VoiceCodec::opus_music,
        std::span{large}.first(voice_payload_limit-3),out)==voice_payload_limit,"normal size limit");
    expect(!build_voice_payload(0,VoiceCodec::opus_music,
        std::span{large}.first(voice_payload_limit-2),out),"normal oversize");
    expect(build_whisper_payload(0,VoiceCodec::opus_voice,channels,{},
        std::span{large}.first(whisper_payload_limit-13),out)==whisper_payload_limit,"whisper size limit");
    expect(!build_whisper_payload(0,VoiceCodec::opus_voice,channels,{},
        std::span{large}.first(whisper_payload_limit-12),out),"whisper oversize");
    expect(build_voice_payload(0,VoiceCodec::opus_voice,audio,out)==5&&out[0]==0&&out[1]==0,
        "wire ID after rollover");
}

void inbound_voice_payloads()
{
    const std::array<std::uint8_t,7> wire{0xff,0xff,0x12,0x34,4,0xab,0xcd};
    const auto normal = parse_incoming_voice(Type::voice,wire);
    expect(normal && normal->voice_id==0xffff && normal->sender_id==0x1234 &&
        normal->codec==VoiceCodec::opus_voice && !normal->whisper &&
        normal->audio.size()==2 && normal->audio.data()==wire.data()+5,
        "S2C borrowed voice fields");
    const auto whisper = parse_incoming_voice(Type::voice_whisper,std::span{wire}.first(6));
    expect(whisper && whisper->whisper && whisper->audio.size()==1,
        "managed one-byte audio behavior");
    for(std::size_t n=0;n<6;++n)
        expect(!parse_incoming_voice(Type::voice,std::span{wire}.first(n)), "short S2C audio");
    expect(!parse_incoming_voice(Type::command,wire), "not voice");
    auto invalid=wire;invalid[4]=127;
    expect(!parse_incoming_voice(Type::voice,invalid), "internal codec not on wire");
    std::array<std::uint8_t,inbound_voice_payload_limit+1> large{};
    for(unsigned c=0;c<=5;++c){
        large[4]=static_cast<std::uint8_t>(c);
        expect(parse_incoming_voice(Type::voice,std::span{large}.first(inbound_voice_payload_limit)).has_value(),
            "valid codec at receive bound");
    }
    expect(!parse_incoming_voice(Type::voice_whisper,large), "oversize S2C voice");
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
        voice_payloads();
        inbound_voice_payloads();
        std::cout << "mssv TeamSpeak packet layout tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
