// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_license.h"
#include "mssv/ts_identity.h"
#include <openssl/evp.h>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
std::vector<std::uint8_t> block(std::uint8_t type)
{
    std::vector<std::uint8_t> b(42);
    for(std::size_t i=1;i<=32;++i)b[i]=static_cast<std::uint8_t>(i);
    b[33]=type;b[37]=1;b[41]=2;
    if(type==0)b.insert(b.end(),{1,2,3,4,'i','s','s','u','e','r',0});
    if(type==2)b.insert(b.end(),{10,1,2,3,4,'s','e','r','v','e','r',0});
    return b;
}
void parsing()
{
    UnverifiedLicenseChain chain;
    const std::array<std::uint8_t,1> empty{1};
    expect(parse_license(empty,chain)&&chain.count==0,"managed empty version-1 chain");
    std::vector<std::uint8_t> wire{1};
    std::array<std::size_t,3> ends{};
    std::size_t index=0;
    for(const auto type:{0,2,32}){
        auto b=block(static_cast<std::uint8_t>(type));
        wire.insert(wire.end(),b.begin(),b.end());ends[index++]=wire.size();
    }
    expect(parse_license(wire,chain)&&chain.count==3,"three blocks");
    expect(chain.blocks[0].type==LicenseBlockType::intermediate&&
        chain.blocks[0].issuer_offset==47&&chain.blocks[0].issuer_size==6,"intermediate issuer");
    expect(chain.blocks[1].type==LicenseBlockType::server&&chain.blocks[1].server_type==10&&
        chain.blocks[1].issuer_offset==ends[0]+47&&chain.blocks[1].issuer_size==6,"server issuer");
    expect(chain.blocks[2].type==LicenseBlockType::ephemeral&&chain.blocks[2].issuer_size==0,"ephemeral");
    std::size_t start=1;
    for(std::size_t i=0;i<chain.count;++i){
        const auto& b=chain.blocks[i];
        expect(b.not_before==license_epoch+1&&b.not_after==license_epoch+2,"time offset");
        expect(b.key.front()==1&&b.key.back()==32,"public key bytes");
        std::array<std::uint8_t,64> digest{};unsigned n=0;
        expect(EVP_Digest(wire.data()+start+1,ends[i]-start-1,digest.data(),&n,EVP_sha512(),nullptr)==1&&
            n==digest.size()&&std::equal(b.hash.begin(),b.hash.end(),digest.begin()),"exact hash range");
        start=ends[i];
    }
    for(std::size_t n=0;n<wire.size();++n){
        const bool valid=n==1||n==ends[0]||n==ends[1];
        expect(parse_license(std::span{wire}.first(n),chain)==valid,"every truncation boundary");
        if(!valid)expect(chain.count==0,"failed parse clears output");
    }
    auto bad=wire;bad[0]=2;expect(!parse_license(bad,chain),"unknown version");
    bad=wire;bad[1]=1;expect(!parse_license(bad,chain),"unknown key kind");
    bad=wire;bad[34]=3;expect(!parse_license(bad,chain),"unknown block type");
    bad=wire;bad[38]=3;expect(!parse_license(bad,chain),"reverse timestamps");
    bad=wire;bad[ends[0]+42]=11;expect(!parse_license(bad,chain),"unknown server type");
    bad=wire;bad.resize(ends[0]);bad.back()='x';
    expect(!parse_license(bad,chain),"unterminated issuer");
    std::vector<std::uint8_t> many{1};
    const auto ephemeral=block(32);
    for(std::size_t i=0;i<max_license_blocks;++i)many.insert(many.end(),ephemeral.begin(),ephemeral.end());
    expect(parse_license(many,chain)&&chain.count==max_license_blocks,"maximum block count");
    many.insert(many.end(),ephemeral.begin(),ephemeral.end());
    expect(!parse_license(many,chain)&&chain.count==0,"excess blocks");
    many.resize(max_license_size+1);
    expect(!parse_license(many,chain),"excess bytes");
}
void proof()
{
    Identity signer,other;
    expect(signer.generate()&&other.generate(),"synthetic identities");
    PublicKeyDer der{},wrong{};
    const auto n=signer.public_der(der);const auto m=other.public_der(wrong);
    expect(n&&m,"public DER");
    std::vector<std::uint8_t> wire{1};
    const auto b=block(32);wire.insert(wire.end(),b.begin(),b.end());
    std::array<std::uint8_t,72> signature{};
    const auto length=signer.sign(wire,signature);
    expect(length.has_value(),"synthetic proof");
    const auto sig=std::span{signature}.first(*length);
    expect(verify_license_proof(std::span{der}.first(*n),wire,sig),"proof over exact bytes");
    expect(!verify_license_proof(std::span{wrong}.first(*m),wire,sig),"wrong signing key");
    wire.back()^=1;
    expect(!verify_license_proof(std::span{der}.first(*n),wire,sig),"modified license");
    wire.back()^=1;signature[0]^=1;
    expect(!verify_license_proof(std::span{der}.first(*n),wire,sig),"malformed signature");
    expect(!verify_license_proof({},wire,sig),"missing key");
}
void pinned_proof()
{
    Identity signer,other;
    expect(signer.generate()&&other.generate(),"synthetic pinned identities");
    PublicPoint pin{},wrong_pin{};
    PublicKeyDer der{},wrong_der{};
    const auto n=signer.public_der(der);const auto m=other.public_der(wrong_der);
    expect(n&&m&&signer.public_point(pin)&&other.public_point(wrong_pin),"pin fixtures");
    std::vector<std::uint8_t> wire{1};
    auto first=block(0);first[41]=4;
    auto last=block(32);last[37]=2;last[41]=3;
    wire.insert(wire.end(),first.begin(),first.end());
    wire.insert(wire.end(),last.begin(),last.end());
    std::array<std::uint8_t,72> signature{},other_sig{};
    const auto length=signer.sign(wire,signature);
    const auto other_length=other.sign(wire,other_sig);
    expect(length&&other_length,"signed time fixture");
    const auto key=std::span{der}.first(*n);
    const auto sig=std::span{signature}.first(*length);
    UnverifiedLicenseChain chain{};
    const auto check=[&](std::uint64_t now){return verify_pinned_license(pin,key,wire,sig,now,chain);};
    expect(check(license_epoch+2)&&chain.count==2,"inclusive intersection start");
    expect(check(license_epoch+3)&&chain.count==2,"inclusive intersection end");
    expect(!check(license_epoch+1)&&chain.count==0,"future child clears result");
    expect(check(license_epoch+2),"restore valid result");
    expect(!check(license_epoch+4)&&chain.count==0,"expired child clears result");
    expect(!check(0)&&!check(UINT64_MAX),"extreme timestamps");
    expect(!verify_pinned_license(wrong_pin,key,wire,sig,license_epoch+2,chain)&&chain.count==0,
        "valid signature under unpinned identity");
    expect(!verify_pinned_license(pin,std::span{wrong_der}.first(*m),wire,
        std::span{other_sig}.first(*other_length),license_epoch+2,chain)&&chain.count==0,
        "self-consistent replacement key and proof rejected");
    expect(!verify_pinned_license(pin,key,wire,{},license_epoch+2,chain),"missing proof");
    wire.back()^=1;
    expect(!check(license_epoch+2),"changed signed bytes");
    wire.back()^=1;
    const std::array<std::uint8_t,1> empty{1};
    const auto empty_length=signer.sign(empty,signature);
    expect(empty_length&&!verify_pinned_license(pin,key,empty,
        std::span{signature}.first(*empty_length),license_epoch+2,chain)&&chain.count==0,
        "signed empty chain rejected");
}
}
int main()
{
    try{parsing();proof();pinned_proof();std::cout<<"mssv license structure tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
