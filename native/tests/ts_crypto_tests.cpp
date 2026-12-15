#include "mssv/ts_crypto.h"
#include <array>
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
}
int main()
{
    try{eax_vectors();material();std::cout<<"mssv crypto primitive tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
