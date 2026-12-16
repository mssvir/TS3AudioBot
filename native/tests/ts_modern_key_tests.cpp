// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_modern_key.h"
#include "mssv/ts_crypto.h"
#include "mssv/ts_identity.h"
#include "mssv/ts_pending_keys.h"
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
void exercise()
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
    CryptoMaterial handed;
    expect(handoff.consume([&](ClientHandshakeMode mode,auto a,auto b,auto secret_bytes)
        noexcept -> std::optional<std::uint64_t>{
        if(mode!=ClientHandshakeMode::modern||!handed.initialize(a,b,secret_bytes))
            return std::nullopt;
        return 1;
    })==1&&!handoff.ready()&&
        handed.derive(Direction::server_to_client,Type::command,{1,0},actual)&&
        actual.key==wanted.key&&actual.nonce==wanted.nonce,"handoff material matches reference");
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
int main(){try{serialization();exercise();std::cout<<"mssv modern key tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
