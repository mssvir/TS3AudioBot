// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_modern_key.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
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
}
}
int main(){try{exercise();std::cout<<"mssv modern key tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
