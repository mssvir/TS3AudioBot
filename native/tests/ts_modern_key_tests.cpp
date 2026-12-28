// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_modern_key.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_pending_keys.h"
#ifdef __linux__
#include "mssv/ts_udp_command_driver.h"
#include "mssv/ts_handshake_fields.h"
#include <poll.h>
#endif
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <string>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
template<std::size_t N> std::array<std::uint8_t,N> hex(std::string_view text)
{
    expect(text.size()==2*N,"fixture size");
    const auto nibble=[](char c){return c<='9'?c-'0':c-'a'+10;};
    std::array<std::uint8_t,N> bytes{};
    for(std::size_t i=0;i<N;++i)bytes[i]=static_cast<std::uint8_t>(
        (nibble(text[i*2])<<4)|nibble(text[i*2+1]));
    return bytes;
}
void serialization()
{
    ClientEkProof ek{};
    ek.public_key.fill(0xff);
    ek.proof[0]=0xfb;ek.proof[1]=0xff;ek.proof_size=2;
    std::array<char,320> out{};
    // 32 bytes of 0xff => 42 '/' characters, then '8='.
    // 0xfb,0xff => '+/8='; only '/' needs TeamSpeak escaping.
    std::string expected="clientek ek=";
    for(unsigned i=0;i<42;++i)expected+=R"(\/)";
    expected+=R"(8= proof=+\/8=)";
    const auto n=build_clientek_command(ek,out);
    expect(n&&std::string_view(out.data(),*n)==expected,"canonical escaped clientek bytes");
    out.fill('x');const auto canary=out;
    expect(!build_clientek_command(ek,std::span{out}.first(*n-1))&&out==canary,"atomic short output");
    ek.proof_size=0;
    expect(!build_clientek_command(ek,out)&&out==canary,"empty proof");
    ek.proof_size=ek.proof.size()+1;
    expect(!build_clientek_command(ek,out)&&out==canary,"oversized proof");
    ek.proof_size=ek.proof.size();ek.proof.fill(0xff);
    expect(build_clientek_command(ek,out).has_value(),"maximum escaped proof");
}
void exercise([[maybe_unused]] bool offline)
{
    const auto scalar=hex<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e5f");
    const auto point=hex<32>("1ac105ea144728da5ebea01e5ee75d70584f1f3cd448b1ec7c2bddda3fbd1f0e");
    const auto base=hex<32>("5866666666666666666666666666666666666666666666666666666666666666");
    const auto chain_hash=hex<32>("a2fe8a1664b9eca281e29b0afbcbefee3f6192733c2747b09acfaaa4abcb671a");
    const auto derived=hex<32>("d0a3405aee95adf0dd09a802f578a650fb4a9cb12e77573336c0001e8b5fc5f5");
    const auto expected=hex<64>("0262e6fb4f5ba232ca7cf3a602f1bc6692a28651b86b769d6d69078dae6966da4c"
        "a0309ec0e1bc89166533ae200d3871fb649a42566128d4508dffe5a1592bd6");
    // Synthetic one-block ephemeral license, with a known public basepoint.
    std::array<std::uint8_t,43> license{};
    license[0]=1;std::copy(base.begin(),base.end(),license.begin()+2);
    license[34]=32;license[38]=1;license[42]=2;
    UnverifiedLicenseChain chain{};
    LicenseKey key{};
    expect(parse_license(license,chain)&&chain.count==1&&chain.blocks[0].hash==chain_hash,
        "public synthetic chain hash");
    expect(derive_license_key(chain,key)&&key==derived,"independent Edwards chain vector");
    TemporaryKey client;
    LicenseKey pub{};ModernSharedSecret secret{};
    expect(client.import_clamped(scalar)&&client.public_key(pub)&&pub==point,
        "independent raw scalar public vector");
    expect(client.shared_secret(key,secret)&&secret==expected,"independent shared hash vector");
    const LicenseKey identity{1};
    expect(!client.shared_secret(identity,secret)&&secret==ModernSharedSecret{},"reject identity");
    auto noncanonical=base;noncanonical.fill(0xff);
    expect(!client.shared_secret(noncanonical,secret),"reject noncanonical");
    auto mixed=hex<32>("9599999999999999999999999999999999999999999999999999999999999999");
    expect(!client.shared_secret(mixed,secret),"reject base plus order-two point");
    auto invalid=chain;invalid.blocks[0].key=identity;
    expect(!derive_license_key(invalid,key)&&key==LicenseKey{},"reject small-order chain block");
    invalid=chain;invalid.count=0;
    expect(!derive_license_key(invalid,key),"reject empty chain activation");
    invalid.count=max_license_blocks+1;
    expect(!derive_license_key(invalid,key),"reject invalid count");
    TemporaryKey a,b;LicenseKey ap{},bp{};ModernSharedSecret ab{},ba{};
    expect(a.generate()&&b.generate()&&a.public_key(ap)&&b.public_key(bp)&&ap!=bp&&
        a.shared_secret(bp,ab)&&b.shared_secret(ap,ba)&&ab==ba,"generated key agreement");
    auto bad=scalar;bad[0]|=1;
    expect(!client.import_clamped(bad)&&!client.ready()&&!client.public_key(pub)&&pub==LicenseKey{},
        "invalid raw scalar clears old key");
    a.reset();expect(!a.shared_secret(bp,ab)&&ab==ModernSharedSecret{},"reset clears state");

    // Compose the actual pin, proof, time, Edwards and IV helpers.
    Identity server,client_identity;
    PublicPoint pin{},client_point{};
    PublicKeyDer der{};
    expect(server.generate()&&client_identity.generate()&&server.public_point(pin)&&
        client_identity.public_point(client_point),"synthetic endpoint and client identities");
    const auto der_size=server.public_der(der);
    std::array<std::uint8_t,72> proof{};
    const auto proof_size=server.sign(license,proof);
    expect(der_size&&proof_size,"signed license fixture");
    const auto presented=std::span{der}.first(*der_size);
    const auto server_proof=std::span{proof}.first(*proof_size);
    std::array<std::uint8_t,10> alpha{};
    std::array<std::uint8_t,54> beta{};
    for(std::size_t i=0;i<alpha.size();++i)alpha[i]=static_cast<std::uint8_t>(i+1);
    for(std::size_t i=0;i<beta.size();++i)beta[i]=static_cast<std::uint8_t>(i+11);
    CryptoMaterial pending,reference;
    ClientEkProof ek{};
    const auto prepare=[&](std::uint64_t now,std::span<const std::uint8_t> b){
        return prepare_modern_session(client,client_identity,pin,presented,license,
            server_proof,now,alpha,b,pending,ek);
    };
    expect(client.import_clamped(scalar)&&prepare(license_epoch+1,beta)&&
        !client.ready()&&pending.ready()&&ek.public_key==point,"one-shot pending preparation");
    expect(reference.initialize(alpha,beta,expected),"independent secret material");
    KeyNonce actual{},wanted{};
    expect(pending.derive(Direction::server_to_client,Type::command,{1,0},actual)&&
        reference.derive(Direction::server_to_client,Type::command,{1,0},wanted)&&
        actual.key==wanted.key&&actual.nonce==wanted.nonce,"pending material matches reference");
    std::array<std::uint8_t,86> transcript{};
    std::copy(point.begin(),point.end(),transcript.begin());
    std::copy(beta.begin(),beta.end(),transcript.begin()+32);
    expect(ek.proof_size>0&&ek.proof_size<=ek.proof.size(),"bounded clientek proof");
    const auto client_proof=std::span{ek.proof}.first(ek.proof_size);
    expect(Identity::verify(client_point,transcript,client_proof),"clientek proof transcript");
    transcript.back()^=1;
    expect(!Identity::verify(client_point,transcript,client_proof),"clientek proof binds beta");
    expect(client.import_clamped(scalar)&&!prepare(license_epoch+1,beta)&&
        client.ready()&&pending.ready()&&ek.proof_size==0,"refuse overwriting ready material");
    expect(pending.derive(Direction::server_to_client,Type::command,{1,0},actual)&&
        actual.key==wanted.key&&actual.nonce==wanted.nonce,"ready material unchanged");
    PendingSessionKeys handoff;
    expect(prepare_modern_session(client,client_identity,pin,presented,license,
        server_proof,license_epoch+1,alpha,beta,handoff,ek)&&
        !client.ready()&&handoff.mode()==ClientHandshakeMode::modern,"modern handoff prepared");
    // The pre-activation proof must be an encrypted ACK under this exact key.
    std::array<std::uint8_t,64> ack_wire{};
    const std::array<std::uint8_t,2> correct_ack{0,1}, wrong_ack{0,2};
    const Header ack_header{7,0,Type::ack,0};
    const auto verify_ack=[&](const CryptoMaterial& key,auto payload, std::uint16_t id){
        auto h=ack_header;h.packet_id=id;
        const auto n=seal_encrypted_packet(key,Direction::server_to_client,h,{id,0},payload,ack_wire);
        return n&&handoff.verifies_clientek_ack(std::span{ack_wire}.first(*n));
    };
    expect(verify_ack(reference,correct_ack,7)&&handoff.ready(),"session encrypted clientek ACK");
    expect(!verify_ack(reference,wrong_ack,8),"wrong ACK target");
    auto different=expected;different[0]^=1;CryptoMaterial other_key;
    expect(other_key.initialize(alpha,beta,different)&&!verify_ack(other_key,correct_ack,9),"wrong session key");
    const auto public_ack=seal_bootstrap_packet(Direction::server_to_client,ack_header,correct_ack,ack_wire);
    expect(public_ack&&!handoff.verifies_clientek_ack(std::span{ack_wire}.first(*public_ack))&&handoff.ready(),
        "public ACK cannot activate pending material");
    CryptoMaterial handed;
    expect(handoff.consume([&](ClientHandshakeMode mode,auto a,auto b,auto secret_bytes)
        noexcept -> std::optional<std::uint64_t>{
        if(mode!=ClientHandshakeMode::modern||!handed.initialize(a,b,secret_bytes))
            return std::nullopt;
        return 1;
    })==1&&!handoff.ready()&&
        handed.derive(Direction::server_to_client,Type::command,{1,0},actual)&&
        actual.key==wanted.key&&actual.nonce==wanted.nonce,"handoff material matches reference");
#ifdef __linux__
    if(!offline){
    // Exercise the same signed fixture through an actual connected UDP
    // transport. The proof and key material cannot be staged separately.
    struct Fd {int fd;~Fd(){if(fd>=0)(void)::close(fd);}};
    Fd udp_peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(udp_peer.fd>=0,"modern owned socket");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(udp_peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"modern owned bind");
    socklen_t address_size=sizeof(address);
    expect(getsockname(udp_peer.fd,reinterpret_cast<sockaddr*>(&address),&address_size)==0,
        "modern owned address");
    std::array<char,64> body{};
    UdpCommandDriver<2,2> driver(body);
    const auto* endpoint=reinterpret_cast<const sockaddr*>(&address);
    const auto stage=[&](std::uint64_t attempt,std::uint64_t now,std::uint64_t deadline){
        return driver.prepare_modern_and_stage(attempt,now,deadline,client,client_identity,
            pin,presented,license,server_proof,license_epoch+1,alpha,beta);
    };
    const std::string_view init="clientinit client_nickname=bot";
    expect(driver.open(endpoint,address_size)==0&&client.import_clamped(scalar)&&
        !stage(2,0,100)&&client.ready()&&stage(1,0,100)&&!client.ready(),
        "modern owned preparation matches attempt");
    expect(!driver.stage_clientek(1,0,100,"clientek ek=AAAA proof=AQ==")&&
        driver.bootstrap_send(alpha).state==UdpSocket::State::invalid&&
        !driver.activate_prepared(1,0,100,init),"modern proof cannot be substituted or activated early");
    expect(driver.poll_clientek(1,0)==ReliablePoll::sent,"modern owned wire acceptance");
    pollfd poller{udp_peer.fd,POLLIN,0};
    expect(poll(&poller,1,1000)==1&&(poller.revents&POLLIN),"modern owned proof readable");
    std::array<std::uint8_t,receive_buffer_limit> raw{},plain{};
    const auto received=recv(udp_peer.fd,raw.data(),raw.size(),0);
    expect(received>0,"modern owned proof datagram");
    const auto decoded=open_bootstrap_packet(Direction::client_to_server,
        std::span{raw}.first(static_cast<std::size_t>(received)),plain);
    ParsedCommandText parsed{};
    expect(decoded&&decoded->header.packet_id==1&&decoded->header.type==Type::command&&
        handshake_detail::parse(std::string_view(reinterpret_cast<const char*>(plain.data()),decoded->size),
            "clientek",2,parsed),"modern owned proof command");
    LicenseKey wire_key{};
    std::array<std::uint8_t,72> wire_proof{};
    const auto wire_size=handshake_detail::decode(handshake_detail::field(parsed,"proof"),wire_proof);
    transcript.back()^=1; // restore exact beta from the earlier tamper check
    expect(handshake_detail::decode(handshake_detail::field(parsed,"ek"),wire_key)==wire_key.size()&&
        wire_key==point&&wire_size&&*wire_size&&
        Identity::verify(client_point,transcript,std::span{wire_proof}.first(*wire_size)),
        "wire proof binds this public key and beta");
    expect(driver.activate_prepared(1,0,100,init)==1&&!driver.ready()&&
        driver.poll_send(1,1)==ReliablePoll::sent,"modern owned session activated once");
    poller.revents=0;
    expect(poll(&poller,1,1000)==1&&(poller.revents&POLLIN),"modern owned init readable");
    const auto init_bytes=recv(udp_peer.fd,raw.data(),raw.size(),0);
    expect(init_bytes>0,"modern owned init datagram");
    const auto opened=open_encrypted_packet(reference,Direction::client_to_server,0,
        std::span{raw}.first(static_cast<std::size_t>(init_bytes)),plain);
    expect(opened&&opened->header.packet_id==2&&opened->header.type==Type::command,
        "wire proof and negotiated material agree");
    expect(driver.close(1)&&driver.open(endpoint,address_size)==0&&client.import_clamped(scalar),
        "modern owned new attempt");
    proof[0]^=1;
    expect(!stage(2,0,100)&&!client.ready()&&driver.fd()<0,"bad proof closes attempt without downgrade");
    proof[0]^=1;
    }
#endif
    expect(client.import_clamped(scalar),"new expired attempt");
    pending.reset();
    expect(!prepare(license_epoch+3,beta)&&!client.ready()&&!pending.ready()&&
        ek.public_key==LicenseKey{}&&ek.proof_size==0,"expired proof consumes attempt");
    expect(client.import_clamped(scalar)&&!prepare(license_epoch+1,std::span{beta}.first(10))&&
        !client.ready()&&!pending.ready(),"no legacy beta downgrade");
    expect(client.import_clamped(scalar),"new attempt");
    proof[0]^=1;
    expect(!prepare(license_epoch+1,beta)&&!client.ready()&&!pending.ready(),"bad proof fails closed");
    proof[0]^=1;
    expect(!prepare(license_epoch+1,beta)&&!pending.ready(),"consumed key cannot retry");
}
}
int main(int argc,char** argv){const bool offline=argc==2&&std::string_view(argv[1])=="--offline";if(argc!=1&&!offline)return 2;try{serialization();exercise(offline);std::cout<<"mssv modern key tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
