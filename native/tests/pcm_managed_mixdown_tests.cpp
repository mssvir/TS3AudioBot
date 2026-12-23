// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_managed_mixdown.h"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using Mix=mssv::PcmManagedMixdown<2>;
using Input=Mix::Input;
using Frame=std::array<std::uint8_t,4>;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
constexpr Frame frame(std::int16_t l,std::int16_t r)
{
    const auto a=static_cast<std::uint16_t>(l),b=static_cast<std::uint16_t>(r);
    return {static_cast<std::uint8_t>(a),static_cast<std::uint8_t>(a>>8),
        static_cast<std::uint8_t>(b),static_cast<std::uint8_t>(b>>8)};
}
void compatibility()
{
    Mix mixer;
    std::array<std::uint8_t,Mix::sender_bytes-4> initial{};
    initial.fill(0x11);
    const auto first=mixer.write(1,initial);
    expect(first.status==Input::accepted&&first.accepted_bytes==initial.size(),"first prefix");
    const auto a=frame(123,-456),b=frame(77,-88);
    std::array<std::uint8_t,8> tail{};
    std::copy(a.begin(),a.end(),tail.begin());
    std::copy(b.begin(),b.end(),tail.begin()+4);
    const auto partial=mixer.write(1,tail);
    expect(partial.status==Input::accepted&&partial.accepted_bytes==4,"partial final prefix");
    const auto full=mixer.write(1,b);
    expect(full.status==Input::full&&full.accepted_bytes==0,"full sender");
    std::array<std::uint8_t,Mix::sender_bytes+8> out{};
    out.fill(0x5a);
    expect(mixer.read(out,4,Mix::sender_bytes)==Mix::sender_bytes,"single sender uncapped");
    expect(std::equal(initial.begin(),initial.end(),out.begin()+4),"preserved prefix");
    expect(std::equal(a.begin(),a.end(),out.begin()+Mix::sender_bytes),"only accepted tail");
    expect(out.front()==0x5a&&out.back()==0x5a,"offset sentinels");
    expect(mixer.read(out,4,4)==0,"rejected suffix not queued");
    expect(mixer.write(1,initial).accepted_bytes==initial.size(),"refill");
    const auto second=mixer.write(2,frame(32767,-32768));
    expect(second.status==Input::accepted&&second.accepted_bytes==4,"second producer");
    expect(mixer.write(3,b).status==Input::capacity,"bounded producer cap");
    out.fill(0x5a);
    expect(!mixer.read(out,1,4)&&!mixer.read(out,4,3)&&!mixer.read(out,out.size(),4),"invalid range");
    expect(mixer.read(out,4,8192)==Mix::multi_read_bytes,"multiple producer cap");
    const auto mixed=frame(32767,-28399);
    expect(std::equal(mixed.begin(),mixed.end(),out.begin()+4),"saturation and signed mix");
    expect(out[3]==0x5a&&out[4+Mix::multi_read_bytes]==0x5a,"no outside writes");
    expect(mixer.read(out,4,8192)==Mix::multi_read_bytes,"drained producer still registered");
    expect(mixer.remove(2)&&mixer.size()==1,"explicit departure");
    expect(mixer.read(out,4,32768)==initial.size()-2*Mix::multi_read_bytes,"single producer cap restored");
    mixer.reset();
    expect(mixer.size()==0&&mixer.read(out,4,4)==0,"reset clears state");
    expect(mixer.write(0,a).status==Input::invalid&&mixer.write(1,{}).status==Input::invalid,"invalid write");
}
void wrapped_partial_prefix()
{
    Mix mixer;
    std::array<std::uint8_t,Mix::sender_bytes> initial{};
    initial.fill(0x11);
    expect(mixer.write(1,initial).accepted_bytes==initial.size(),"fill");
    std::array<std::uint8_t,Mix::sender_bytes> out{};
    expect(mixer.read(out,0,8)==8,"release eight bytes");
    std::array<std::uint8_t,12> tail{1,2,3,4,5,6,7,8,9,10,11,12};
    expect(mixer.write(1,tail).accepted_bytes==8,"wrapped partial write");
    expect(mixer.read(out,0,out.size())==out.size(),"read full wrapped ring");
    expect(std::all_of(out.begin(),out.end()-8,[](auto x){return x==0x11;})&&
        std::equal(tail.begin(),tail.begin()+8,out.end()-8),"wrapped prefix exact order");
    expect(mixer.read(out,0,4)==0,"suffix not silently admitted");
}
void oversized_prefix()
{
    Mix mixer;
    std::array<std::uint8_t,Mix::sender_bytes+4> pcm{};
    expect(mixer.write(1,pcm).accepted_bytes==Mix::sender_bytes,"oversized valid prefix");
    std::array<std::uint8_t,Mix::sender_bytes+4> out{};
    out.fill(0x5a);
    expect(mixer.read(out,0,out.size())==Mix::sender_bytes&&out.back()==0x5a,"read bound");
}
}
int main()
{
    try{compatibility();wrapped_partial_prefix();oversized_prefix();std::cout<<"PCM managed mixdown policy tests: ok\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
