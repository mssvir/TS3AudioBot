#include "mssv/ts_crypto.h"
#include <array>
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void eax_vectors()
{
    KeyNonce k;
    k.key={0x23,0x39,0x52,0xde,0xe4,0xd5,0xed,0x5f,0x9b,0x9c,0x6d,0x6f,0xf8,0x0f,0xf4,0x78};
    k.nonce={0x62,0xec,0x67,0xf9,0xc3,0xa4,0xa4,0x07,0xfc,0xb2,0xa8,0xc4,0x90,0x31,0xa8,0xb3};
    const std::array<std::uint8_t,8> h{0x6b,0xfb,0x91,0x4f,0xd0,0x7e,0xae,0x6b};
    Tag tag{};
    expect(eax_seal(k,h,{}, {},tag) && tag==Tag{0xe0,0x37,0x83,0x0e,0x83,0x89,0xf2,0x7b},
        "published EAX empty-message vector");
    expect(eax_open(k,h,{},tag,{}),"empty open");
    k.key={0x91,0x94,0x5d,0x3f,0x4d,0xcb,0xee,0x0b,0xf4,0x5e,0xf5,0x22,0x55,0xf0,0x95,0xa4};
    k.nonce={0xbe,0xca,0xf0,0x43,0xb0,0xa2,0x3d,0x84,0x31,0x94,0xba,0x97,0x2c,0x66,0xde,0xbd};
    const std::array<std::uint8_t,8> h2{0xfa,0x3b,0xfd,0x48,0x06,0xeb,0x53,0xfa};
    const std::array<std::uint8_t,2> message{0xf7,0xfb};
    std::array<std::uint8_t,2> cipher{},plain{};
    expect(eax_seal(k,h2,message,cipher,tag) && cipher==std::array<std::uint8_t,2>{0x19,0xdd} &&
        tag==Tag{0x5c,0x4c,0x93,0x31,0x04,0x9d,0x0b,0xda},"published EAX nonempty vector");
    expect(eax_open(k,h2,cipher,tag,plain) && plain==message,"vector open");
    auto bad=tag;bad[7]^=1;plain.fill(0x55);
    expect(!eax_open(k,h2,cipher,bad,plain) && plain==std::array<std::uint8_t,2>{0x55,0x55},"bad tag no plaintext");
    cipher[0]^=1;
    expect(!eax_open(k,h2,cipher,tag,plain),"bad ciphertext");
    cipher[0]^=1;
    auto badh=h2;badh[0]^=1;
    expect(!eax_open(k,badh,cipher,tag,plain),"bad associated header");
    expect(!eax_open(k,h2,cipher,tag,std::span{plain}.first(1)),"short output");
}
void material()
{
    CryptoMaterial m;
    KeyNonce a,b;
    Tag signature{};
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    expect(!m.derive(Direction::client_to_server,Type::command,{0,0},a),"uninitialized");
    expect(m.initialize(alpha,beta,shared)&&m.signature(signature),"initialize");
    expect(m.derive(Direction::client_to_server,Type::command,{0,0},a),"derive");
    expect(m.derive(Direction::client_to_server,Type::command,{0x1234,0},b)&&
        (a.key[0]^b.key[0])==0x12 && (a.key[1]^b.key[1])==0x34 && a.nonce==b.nonce,"ID xor");
    expect(m.derive(Direction::server_to_client,Type::command,{0,0},b)&&a.nonce!=b.nonce,"direction separation");
    expect(m.derive(Direction::client_to_server,Type::command,{0,1},b)&&a.nonce!=b.nonce,"generation separation");
    expect(m.derive(Direction::client_to_server,Type::ack,{0,0},b)&&a.nonce!=b.nonce,"type separation");
    expect(!m.initialize(alpha,std::span{beta}.first(9),shared)&&!m.ready(),"invalid init clears");
    expect(!m.signature(signature)&&signature==Tag{},"reset signature");
    const std::array<std::uint8_t,54> beta2{};
    const std::array<std::uint8_t,64> shared2{};
    expect(m.initialize(alpha,beta2,shared2)&&m.derive(Direction::client_to_server,Type::command,{0,0},b)&&a.nonce!=b.nonce,
        "long IV");
    m.reset();expect(!m.ready(),"explicit reset");
}
// Independently calculated synthetic known answers. No live session keys.
void reference_packet(Direction direction,Header header,std::uint32_t generation,
    std::size_t beta_size,std::span<const std::uint8_t> payload,const Tag& expected_signature,
    const Block& expected_key,const Block& expected_nonce,std::span<const std::uint8_t> expected_wire)
{
    std::array<std::uint8_t,10> alpha{};
    std::array<std::uint8_t,54> beta{};
    std::array<std::uint8_t,64> shared{};
    for(std::size_t i=0;i<alpha.size();++i)alpha[i]=static_cast<std::uint8_t>(i);
    for(std::size_t i=0;i<beta.size();++i)beta[i]=static_cast<std::uint8_t>(0xa0+i);
    for(std::size_t i=0;i<shared.size();++i)shared[i]=static_cast<std::uint8_t>(0x55+3*i);
    CryptoMaterial material;
    expect(material.initialize(alpha,std::span{beta}.first(beta_size),
        std::span{shared}.first(10+beta_size)),"reference material");
    Tag signature{};KeyNonce derived;
    expect(material.signature(signature)&&signature==expected_signature,"exact reference signature");
    const Sequence sequence{header.packet_id,generation};
    expect(material.derive(direction,header.type,sequence,derived)&&
        derived.key==expected_key&&derived.nonce==expected_nonce,"exact reference key and nonce");
    std::array<std::uint8_t,64> raw{};
    const auto n=seal_encrypted_packet(material,direction,header,sequence,payload,raw);
    expect(n&&*n==expected_wire.size()&&std::equal(expected_wire.begin(),expected_wire.end(),raw.begin()),
        "exact reference wire");
    std::array<std::uint8_t,32> output{};
    const auto opened=open_encrypted_packet(material,direction,generation,expected_wire,output);
    expect(opened&&opened->size==payload.size()&&std::equal(payload.begin(),payload.end(),output.begin()),
        "open independent wire reference");
}
void session_reference_vectors()
{
    reference_packet(Direction::client_to_server,
        Header{4660,43981,static_cast<Type>(2),32},7u,10,
        std::array<std::uint8_t,4>{0x01,0x02,0x03,0x04},
        Tag{0x07,0x95,0x32,0x9d,0x9b,0x0d,0xd4,0x8a},
        Block{0x30,0x63,0x28,0x8f,0x18,0x99,0x4c,0x26,0x64,0xe4,0x4c,0xfe,0x01,0x59,0x5e,0xf0},
        Block{0x02,0xa7,0x1f,0xe9,0xe1,0x4a,0x57,0x5d,0x6b,0xd3,0xf8,0x6b,0x55,0xe6,0x82,0x49},
        std::array<std::uint8_t,17>{0x5d,0x2b,0xc9,0xd4,0x49,0x2d,0x32,0x5b,0x12,0x34,0xab,0xcd,0x22,0x43,0x9a,0x13,0x28});
    reference_packet(Direction::server_to_client,
        Header{65535,0,static_cast<Type>(6),0},16909060u,54,
        std::array<std::uint8_t,2>{0x12,0x34},
        Tag{0x0a,0x2a,0x58,0x9b,0xac,0x9c,0x0d,0x70},
        Block{0x1b,0xbf,0x69,0x15,0x94,0x62,0x31,0xe0,0xc3,0x63,0xfd,0x71,0x6b,0x25,0x6b,0x85},
        Block{0x2a,0xfe,0x75,0x70,0xba,0x37,0xe5,0x9c,0x18,0xf1,0x25,0xbf,0x71,0x2c,0x0c,0xb1},
        std::array<std::uint8_t,13>{0x59,0xde,0xed,0xe5,0x0c,0x97,0x56,0x4b,0xff,0xff,0x06,0xc8,0x2d});
    reference_packet(Direction::server_to_client,
        Header{0,0,static_cast<Type>(4),0},4294967295u,10,
        std::array<std::uint8_t,0>{},
        Tag{0x07,0x95,0x32,0x9d,0x9b,0x0d,0xd4,0x8a},
        Block{0x7c,0xce,0x8b,0x72,0xb7,0x76,0x11,0x3b,0x90,0xe6,0x24,0x59,0xaf,0x0d,0xb2,0x73},
        Block{0x72,0x85,0x22,0x00,0x6b,0x50,0x20,0x0b,0xe3,0x80,0x87,0xc8,0x76,0x7b,0x47,0x3b},
        std::array<std::uint8_t,11>{0xe3,0x58,0x59,0x7f,0x64,0xe3,0x85,0x27,0x00,0x00,0x04});
    reference_packet(Direction::client_to_server,
        Header{0,0,static_cast<Type>(3),32},1u,54,
        std::array<std::uint8_t,32>{0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f},
        Tag{0x0a,0x2a,0x58,0x9b,0xac,0x9c,0x0d,0x70},
        Block{0x88,0x13,0xb8,0x50,0x99,0xa9,0x7e,0x51,0x17,0x7c,0x83,0x86,0xc6,0xed,0x1e,0xf8},
        Block{0x72,0x15,0xd4,0x22,0xb9,0x29,0x1f,0x1e,0x6e,0x74,0xf9,0xfd,0xae,0xfd,0x9f,0xf9},
        std::array<std::uint8_t,45>{0xb7,0x2e,0x00,0xdc,0x3a,0x37,0xcc,0x1f,0x00,0x00,0x00,0x00,0x23,0x93,0xcd,0x5b,0xdc,0x9c,0x7a,0xf3,0xbd,0x03,0x13,0xe1,0x9a,0x0a,0x8b,0xd4,0xa8,0xce,0x89,0xd7,0x60,0xce,0x7f,0x16,0x33,0x28,0xd2,0xe8,0x51,0xac,0x11,0x12,0x84});
}
void bootstrap_codec()
{
    const std::array<std::uint8_t,4> data{1,2,3,4};
    const std::array<std::uint8_t,17> expected{
        0x5a,0xf8,0x84,0xd6,0x2b,0x31,0xaa,0x66,0x00,0x01,0x00,0x00,0x22,0xff,0x1a,0xe1,0x24};
    const Header header{1,0,Type::command,0x20};
    std::array<std::uint8_t,32> raw{};
    const auto size=seal_bootstrap_packet(Direction::client_to_server,header,data,raw);
    expect(size&&*size==expected.size()&&std::equal(expected.begin(),expected.end(),raw.begin()),
        "exact bootstrap wire");
    std::array<std::uint8_t,4> output{};
    const auto decoded=open_bootstrap_packet(Direction::client_to_server,expected,output);
    expect(decoded&&decoded->size==data.size()&&decoded->header.packet_id==1&&output==data,
        "bootstrap decode is untrusted");
    output.fill(0x55);
    for(std::size_t i=0;i<*size;++i){
        raw[i]^=1;
        expect(!open_bootstrap_packet(Direction::client_to_server,std::span{raw}.first(*size),output)&&
            output==std::array<std::uint8_t,4>{0x55,0x55,0x55,0x55},"damaged bootstrap packet rejected");
        raw[i]^=1;
    }
    auto forbidden=header;forbidden.type=Type::init1;
    expect(!seal_bootstrap_packet(Direction::client_to_server,forbidden,data,raw),"init uses separate path");
    forbidden=header;forbidden.flags|=0x80;
    expect(!seal_bootstrap_packet(Direction::client_to_server,forbidden,data,raw),"plain uses separate path");
    expect(!seal_bootstrap_packet(static_cast<Direction>(99),header,data,raw),"invalid direction");
    expect(!seal_bootstrap_packet(Direction::client_to_server,header,data,std::span{raw}.first(16)),
        "short bootstrap output");
    const std::array<std::uint8_t,13> ack1{
        0x58,0xa6,0x9c,0xf2,0xce,0xef,0xf6,0x5a,0x00,0x01,0x06,0xfe,0x19};
    const std::array<std::uint8_t,13> ack2{
        0x01,0xf8,0xde,0xff,0x90,0x36,0xf0,0x76,0x00,0x02,0x06,0xfe,0x1a};
    const std::array<std::uint8_t,13> ack3{
        0xc9,0x5f,0xa7,0x8d,0xfb,0x7e,0x8d,0x93,0x00,0x03,0x06,0xfe,0x1b};
    expect(match_early_bootstrap_ack(ack1,1),"expected early clientek ack");
    expect(!match_early_bootstrap_ack(ack1,2)&&!match_early_bootstrap_ack(ack2,1)&&
        !match_early_bootstrap_ack(ack3,1),"reject unrelated or late early ack");
    auto bad=ack1;bad[0]^=1;
    expect(!match_early_bootstrap_ack(bad,1),"corrupt early ack");
    CryptoMaterial session;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    expect(session.initialize(alpha,beta,shared)&&
        !open_encrypted_packet(session,Direction::server_to_client,0,ack1,output),
        "no automatic bootstrap downgrade in session codec");
}
void plain_codecs()
{
    const std::array<std::uint8_t,3> data{1,2,3};
    std::array<std::uint8_t,64> raw{};
    const Header init{101,0,Type::init1,0x80};
    const std::array<std::uint8_t,16> expected_init{
        'T','S','3','I','N','I','T','1',0,101,0,0,0x88,1,2,3};
    const auto n=seal_init1_packet(Direction::client_to_server,init,data,raw);
    expect(n&&*n==expected_init.size()&&std::equal(expected_init.begin(),expected_init.end(),raw.begin()),
        "exact init1 prefix and wire");
    const auto received=open_init1_packet(Direction::client_to_server,expected_init);
    expect(received&&received->header.packet_id==101&&
        std::equal(received->payload.begin(),received->payload.end(),data.begin()),"init1 borrowed view");
    auto bad_init=expected_init;bad_init[0]^=1;
    expect(!open_init1_packet(Direction::client_to_server,bad_init),"wrong init prefix");
    bad_init=expected_init;bad_init.back()^=1;
    expect(open_init1_packet(Direction::client_to_server,bad_init).has_value(),
        "init prefix does not authenticate payload");
    bad_init=expected_init;bad_init[12]=0x08;
    expect(open_init1_packet(Direction::client_to_server,bad_init).has_value(),"legacy init receive flags");
    auto wrong_init=init;wrong_init.packet_id=100;
    expect(!seal_init1_packet(Direction::client_to_server,wrong_init,data,raw),"wrong init send ID");
    wrong_init=init;wrong_init.flags=0;
    expect(!seal_init1_packet(Direction::client_to_server,wrong_init,data,raw),"missing init send flag");
    expect(!seal_init1_packet(Direction::client_to_server,init,data,std::span{raw}.first(15)),
        "short init output");
    CryptoMaterial material;
    const Header voice{7,0,Type::voice,0x80};
    expect(!seal_plain_packet(material,Direction::server_to_client,voice,data,raw),"no pre-key plain send");
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    expect(material.initialize(alpha,beta,shared),"plain material");
    const std::array<std::uint8_t,14> expected_voice{
        0x67,0x68,0x03,0x3e,0x21,0x64,0x68,0x24,0,7,0x80,1,2,3};
    const auto vn=seal_plain_packet(material,Direction::server_to_client,voice,data,raw);
    expect(vn&&*vn==expected_voice.size()&&std::equal(expected_voice.begin(),expected_voice.end(),raw.begin()),
        "exact plain voice wire");
    const auto view=open_plain_packet(material,Direction::server_to_client,expected_voice);
    expect(view&&view->payload.size()==data.size()&&view->header.type==Type::voice&&
        std::equal(view->payload.begin(),view->payload.end(),data.begin()),"plain voice borrowed view");
    auto modified=expected_voice;modified.back()^=1;
    expect(open_plain_packet(material,Direction::server_to_client,modified).has_value(),
        "fake signature does not authenticate data");
    modified=expected_voice;modified[9]^=1;
    expect(open_plain_packet(material,Direction::server_to_client,modified).has_value(),
        "fake signature does not authenticate packet ID");
    modified=expected_voice;modified[0]^=1;
    expect(!open_plain_packet(material,Direction::server_to_client,modified),"wrong plain prefix");
    for(const auto type:{Type::voice,Type::voice_whisper,Type::ping,Type::pong,Type::ack_low}){
        auto h=voice;h.type=type;
        const auto count=seal_plain_packet(material,Direction::server_to_client,h,data,raw);
        expect(count&&open_plain_packet(material,Direction::server_to_client,std::span{raw}.first(*count)),
            "allowed legacy cleartext type");
    }
    for(const auto type:{Type::command,Type::command_low,Type::ack,Type::init1}){
        auto h=voice;h.type=type;
        expect(!seal_plain_packet(material,Direction::server_to_client,h,data,raw),
            "reject inappropriate cleartext type");
        modified=expected_voice;modified[10]=0x80|static_cast<std::uint8_t>(type);
        expect(!open_plain_packet(material,Direction::server_to_client,modified),
            "reject inappropriate received cleartext type");
    }
    modified=expected_voice;modified[10]=0;
    expect(!open_plain_packet(material,Direction::server_to_client,modified),"missing plain flag");
    std::array<std::uint8_t,3> output{};
    expect(!open_encrypted_packet(material,Direction::server_to_client,0,expected_voice,output),
        "cleartext never accepted by session encrypted codec");
    material.reset();
    expect(!open_plain_packet(material,Direction::server_to_client,expected_voice),"reset plain material");
}
void overlapping_crypto_buffers()
{
    KeyNonce key;
    std::array<std::uint8_t,64> bytes{};
    bytes.fill(0x55);
    const auto original=bytes;
    const std::array<std::uint8_t,3> header{1,2,3};
    Tag tag{};tag.fill(0x66);const auto original_tag=tag;
    expect(!eax_seal(key,header,std::span{bytes}.first(4),std::span{bytes}.subspan(1,4),tag)&&
        bytes==original&&tag==original_tag,"primitive overlapping seal untouched");
    expect(!eax_seal(key,std::span{bytes}.first(3),std::span{bytes}.subspan(8,4),
        std::span{bytes}.first(4),tag)&&bytes==original,"header alias rejected");
    expect(!eax_seal(key,header,tag,bytes,tag)&&tag==original_tag,"tag aliases plaintext");
    expect(eax_seal(key,header,std::span{bytes}.first(4),std::span{bytes}.subspan(4,4),tag),
        "adjacent primitive buffers");
    const auto encrypted=bytes;
    expect(!eax_open(key,header,std::span{bytes}.subspan(4,4),tag,
        std::span{bytes}.subspan(5,4))&&bytes==encrypted,"overlapping open untouched");
    expect(eax_open(key,header,std::span{bytes}.subspan(4,4),tag,std::span{bytes}.first(4))&&
        std::equal(bytes.begin(),bytes.begin()+4,original.begin()),"adjacent primitive open");
    CryptoMaterial material;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    expect(material.initialize(alpha,beta,shared),"alias material");
    const auto direction=Direction::client_to_server;
    const Header command{1,0,Type::command,0x20};
    const Header init{101,0,Type::init1,0x80};
    const Header voice{1,0,Type::voice,0x80};
    bytes=original;
    expect(!seal_encrypted_packet(material,direction,command,{1,0},
        std::span{bytes}.subspan(8,4),bytes)&&bytes==original,"session header overlap");
    expect(!seal_bootstrap_packet(direction,command,std::span{bytes}.subspan(8,4),bytes)&&
        bytes==original,"bootstrap header overlap");
    expect(!seal_init1_packet(direction,init,std::span{bytes}.subspan(8,4),bytes)&&
        bytes==original,"init prefix overlap");
    expect(!seal_plain_packet(material,direction,voice,std::span{bytes}.subspan(8,4),bytes)&&
        bytes==original,"plain prefix overlap");
    const auto payload=std::span{bytes}.subspan(17,4);
    const auto n=seal_encrypted_packet(material,direction,command,{1,0},payload,bytes);
    expect(n&&*n==17,"adjacent session seal");
    const auto saved=bytes;
    expect(!open_encrypted_packet(material,direction,0,std::span{bytes}.first(*n),
        std::span{bytes}.subspan(1,4))&&bytes==saved,"session open overlap untouched");
    expect(open_encrypted_packet(material,direction,0,std::span{bytes}.first(*n),payload).has_value(),
        "adjacent session open");
    const auto b=seal_bootstrap_packet(direction,command,payload,bytes);
    expect(b&&*b==17,"adjacent bootstrap seal");
    const auto saved_bootstrap=bytes;
    expect(!open_bootstrap_packet(direction,std::span{bytes}.first(*b),
        std::span{bytes}.subspan(1,4))&&bytes==saved_bootstrap,"bootstrap open overlap untouched");
    expect(open_bootstrap_packet(direction,std::span{bytes}.first(*b),payload).has_value(),
        "adjacent bootstrap open");
}
void packet_codec()
{
    CryptoMaterial material;
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    expect(material.initialize(alpha,beta,shared),"packet material");
    const std::array<std::uint8_t,4> data{1,2,3,4};
    std::array<std::uint8_t,32> raw{};
    std::array<std::uint8_t,4> output{};
    const Header header{0x1234,0xabcd,Type::command,0x20};
    const Sequence sequence{0x1234,7};
    const auto n=seal_encrypted_packet(material,Direction::client_to_server,header,sequence,data,raw);
    expect(n && *n==17 && raw[8]==0x12 && raw[9]==0x34 && raw[10]==0xab &&
        raw[11]==0xcd && raw[12]==0x22,"wire header");
    const auto opened=open_encrypted_packet(material,Direction::client_to_server,7,std::span{raw}.first(*n),output);
    expect(opened && opened->header.packet_id==header.packet_id &&
        opened->header.client_id==header.client_id && opened->generation==7 &&
        opened->size==data.size() && output==data,"packet open");
    output.fill(0x55);
    expect(!open_encrypted_packet(material,Direction::client_to_server,8,std::span{raw}.first(*n),output)
        && output==std::array<std::uint8_t,4>{0x55,0x55,0x55,0x55},"wrong generation");
    expect(!open_encrypted_packet(material,Direction::server_to_client,7,std::span{raw}.first(*n),output),
        "wrong direction");
    for(std::size_t i=0;i<*n;++i){
        raw[i]^=1;
        expect(!open_encrypted_packet(material,Direction::client_to_server,7,std::span{raw}.first(*n),output),
            "tampered packet");
        raw[i]^=1;
    }
    expect(!seal_encrypted_packet(material,Direction::client_to_server,header,{0x1235,7},data,raw),
        "sequence mismatch");
    auto fake=header;fake.flags|=0x80;
    expect(!seal_encrypted_packet(material,Direction::client_to_server,fake,sequence,data,raw),
        "fake signature path excluded");
    material.reset();
    expect(!open_encrypted_packet(material,Direction::client_to_server,7,std::span{raw}.first(*n),output),
        "reset material");
}
}
int main()
{
    try{eax_vectors();material();session_reference_vectors();bootstrap_codec();plain_codecs();overlapping_crypto_buffers();packet_codec();std::cout<<"mssv crypto primitive tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
