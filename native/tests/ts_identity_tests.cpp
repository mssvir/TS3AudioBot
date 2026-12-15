#include "mssv/ts_identity.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    Identity a,b;
    std::array<std::uint8_t,32> scalar{};
    expect(!a.import_scalar(scalar),"zero rejected");
    scalar.fill(0xff);expect(!a.import_scalar(scalar),"out of range rejected");
    scalar.fill(0);scalar.back()=1;
    expect(a.import_scalar(scalar),"fixture scalar one");
    const PublicPoint generator{4,
        0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,
        0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96,
        0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,
        0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5};
    PublicPoint pa{},pb{};
    expect(a.public_point(pa)&&pa==generator,"P256 generator");
    PublicKeyDer der{};
    const auto n=a.public_der(der);
    expect(n&&*n==77&&der[0]==0x30&&der[1]==75&&der[2]==3&&der[4]==7&&der[8]==32&&
        der[9]==2&&der[10]==32&&std::equal(pa.begin()+1,pa.begin()+33,der.begin()+11),"DER fixture");
    PublicPoint parsed{};
    expect(Identity::parse_public_der(std::span{der}.first(*n),parsed)&&parsed==pa,"public import");
    std::array<std::uint8_t,44> priv{};
    const auto pn=a.private_der(priv);
    const std::array<std::uint8_t,12> expected_private{0x30,10,3,2,6,0xc0,2,1,32,2,1,1};
    expect(pn&&*pn==expected_private.size()&&std::equal(expected_private.begin(),expected_private.end(),priv.begin()),
        "exact private DER");
    Identity imported;
    expect(imported.import_private_der(std::span{priv}.first(*pn))&&imported.public_point(parsed)&&parsed==pa,
        "private import");
    std::array<std::uint8_t,80> combined=der;
    combined[1]=78;combined[5]=0x80;combined[77]=2;combined[78]=1;combined[79]=1;
    expect(imported.import_private_der(combined)&&imported.public_point(parsed)&&parsed==pa,"combined import");
    combined[79]=2;
    expect(!imported.import_private_der(combined)&&!imported.ready(),"mismatched combined key");
    auto malformed=priv;malformed[1]=11;
    expect(!imported.import_private_der(std::span{malformed}.first(*pn)),"wrong length");
    expect(!imported.import_private_der(std::span{der}.first(*n)),"public not private");
    expect(!Identity::parse_public_der(std::span{priv}.first(*pn),parsed),"private not public");
    ClientUid uid1{},uid2{};
    expect(a.uid(uid1)&&a.uid(uid2)&&uid1==uid2&&uid1.back()=='=',"stable UID");
    expect(b.generate()&&b.public_point(pb)&&pb!=pa,"generated identity");
    SharedSecret ab{},ba{};
    expect(a.legacy_shared_secret(pb,ab)&&b.legacy_shared_secret(pa,ba)&&ab==ba,"ECDH agreement");
    auto invalid=pb;invalid.fill(0);
    expect(!a.legacy_shared_secret(invalid,ba)&&ba==SharedSecret{},"invalid point rejected");
    std::array<std::uint8_t,4> data{1,2,3,4};
    std::array<std::uint8_t,72> sig{};
    const auto length=a.sign(data,sig);
    expect(length&&Identity::verify(pa,data,std::span{sig}.first(*length)),"ECDSA verify");
    expect(!Identity::verify(pb,data,std::span{sig}.first(*length)),"wrong key");
    data[0]^=1;expect(!Identity::verify(pa,data,std::span{sig}.first(*length)),"modified data");
    a.reset();expect(!a.ready()&&!a.public_point(pa)&&!a.sign(data,sig),"reset");
}
}
int main(){try{exercise();std::cout<<"mssv identity tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
