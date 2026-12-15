#include "mssv/ts_quicklz.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
namespace {
using D=mssv::ts::QuickLzDecoder;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void vectors()
{
    std::array<std::uint8_t,40> output{};
    const std::array<std::uint8_t,6> raw{0x44,6,3,'a','b','c'};
    expect(D::decode(raw,output).status==D::Status::ok && output[2]=='c',"raw short");
    const std::array<std::uint8_t,12> long_raw{0x46,12,0,0,0,3,0,0,0,'a','b','c'};
    expect(D::decode(long_raw,output).size==3 && output[1]=='b',"raw long");
    const std::array<std::uint8_t,10> literal{0x45,10,3,0,0,0,0x80,'a','b','c'};
    expect(D::decode(literal,output).status==D::Status::ok && output[0]=='a' && output[2]=='c',"literal");
    const std::array<std::uint8_t,7> empty{0x45,7,0,0,0,0,0x80};
    expect(D::decode(empty,output).status==D::Status::ok,"empty");
    // Literal abc at offsets 0..2, then a 12-byte overlapping match at
    // hash 0x457 (hash of little-endian 0x636261 is 0x457), final 10 literals.
    const std::array<std::uint8_t,22> match{0x45,22,25,8,0,0,0x80,'a','b','c',
        0x7a,0x45,'0','1','2','3','4','5','6','7','8','9'};
    const auto decoded=D::decode(match,output);
    expect(decoded.status==D::Status::ok && decoded.size==25,"overlap reference");
    for(std::size_t i=0;i<15;++i)expect(output[i]=="abc"[i%3],"repeated data");
    for(std::size_t i=0;i<10;++i)expect(output[15+i]=='0'+i,"tail");
    expect(D::decode(match,std::span{output}.first(24)).status==D::Status::insufficient_space,"short output");
    for(std::size_t n=0;n<match.size();++n)
        expect(D::decode(std::span{match}.first(n),output).status!=D::Status::ok,"truncated");
    auto bad=match;bad[3]=1;
    expect(D::decode(bad,output).status==D::Status::invalid,"reference before output");
    bad=match;bad[6]=0;
    expect(D::decode(bad,output).status==D::Status::invalid,"missing control sentinel");
    bad=match;bad[0]=0x4d;
    expect(D::decode(bad,output).status==D::Status::unsupported,"wrong level");
    const std::array<std::uint8_t,9> excessive{0x47,9,0,0,0,0,0,16,0};
    expect(D::decode(excessive,output).status==D::Status::invalid,"decompression limit");
}
}
int main()
{
    try{vectors();std::cout<<"mssv QuickLZ decoder tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
