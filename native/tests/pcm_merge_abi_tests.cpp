// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_processing.h"
#include "mssv/native_audio_codec_pipes.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool ok,const char* text) {if(!ok)throw std::runtime_error(text);}
void cases()
{
    constexpr uint32_t count=19;
    std::array<uint8_t,count*2+2> input{}, output{};
    std::array<int32_t,count+2> sum{}, expected{};
    input.fill(0x5a);output.fill(0x5a);
    sum.front()=expected.front()=123;sum.back()=expected.back()=456;
    for(uint32_t i=0;i<count;++i) {
        const auto sample=static_cast<int16_t>(i%2? -30000:30000);
        const auto bits=static_cast<uint16_t>(sample);
        input[1+i*2]=static_cast<uint8_t>(bits);
        input[2+i*2]=static_cast<uint8_t>(bits>>8);
        sum[i+1]=expected[i+1]=(i==0?std::numeric_limits<int32_t>::max():i==1?std::numeric_limits<int32_t>::min():0);
        expected[i+1]=static_cast<int32_t>(static_cast<uint32_t>(expected[i+1])+static_cast<uint32_t>(sample));
    }
    const auto original=input;
    require(mssv_pcm_mix_abi_version()==1,"version");
    require(mssv_pcm_mix_accumulate(input.data()+1,sum.data()+1,count)==0&&sum==expected&&input==original,
        "unaligned vector and tail, signed wrap, canaries");
    require(mssv_pcm_mix_finish(sum.data()+1,output.data()+1,count)==0&&sum==expected,"pack");
    for(uint32_t i=0;i<count;++i) {
        const auto bits=static_cast<uint16_t>(std::clamp(expected[i+1],int32_t{-32768},int32_t{32767}));
        require(output[1+i*2]==static_cast<uint8_t>(bits)&&output[2+i*2]==static_cast<uint8_t>(bits>>8),"packed sample");
    }
    require(output.front()==0x5a&&output.back()==0x5a,"output canaries");
    const auto saved=output;
    require(mssv_pcm_mix_accumulate(nullptr,sum.data(),1)==-1&&
        mssv_pcm_mix_accumulate(input.data(),nullptr,1)==-1&&
        mssv_pcm_mix_accumulate(input.data(),sum.data(),MSSV_PCM_MAX_BYTES/2+1)==-1&&sum==expected,"invalid add");
    require(mssv_pcm_mix_finish(nullptr,output.data(),1)==-1&&
        mssv_pcm_mix_finish(sum.data(),nullptr,1)==-1&&
        mssv_pcm_mix_finish(sum.data(),output.data(),MSSV_PCM_MAX_BYTES/2+1)==-1&&output==saved,"invalid pack");
    require(mssv_pcm_mix_accumulate(nullptr,nullptr,0)==0&&mssv_pcm_mix_finish(nullptr,nullptr,0)==0,"empty");
    // Clip only once, after all streams have been accumulated.
    std::array<uint8_t,2> plus{0x30,0x75},minus{0xd0,0x8a},out{};
    int32_t value=0;
    require(mssv_pcm_mix_accumulate(plus.data(),&value,1)==0&&
        mssv_pcm_mix_accumulate(plus.data(),&value,1)==0&&
        mssv_pcm_mix_accumulate(minus.data(),&value,1)==0&&
        mssv_pcm_mix_finish(&value,out.data(),1)==0&&out==plus,"sum before clipping");
}
class Producer final:public mssv::audio::PassiveProducer {
    std::vector<std::uint8_t> data_;std::size_t cursor_=0;std::uint16_t tag_;
public:
    Producer(const std::vector<std::int16_t>& samples,std::uint16_t tag):tag_(tag){
        for(auto sample:samples){auto bits=static_cast<std::uint16_t>(sample);
            data_.push_back(static_cast<std::uint8_t>(bits));data_.push_back(static_cast<std::uint8_t>(bits>>8));}
    }
    mssv::audio::Read read(std::span<std::uint8_t> out)override{
        auto n=std::min(out.size(),data_.size()-cursor_);
        std::copy_n(data_.begin()+static_cast<std::ptrdiff_t>(cursor_),n,out.begin());cursor_+=n;
        mssv::audio::Meta meta{};meta.in.sender=tag_;return {n,meta,true};
    }
};
void merge_fixture(std::size_t offset,std::size_t request,const std::vector<std::vector<std::int16_t>>& tracks){
    mssv::audio::PassiveMergePipe pipe;
    std::vector<std::size_t> cursor(tracks.size());
    for(std::size_t i=0;i<tracks.size();++i){
        std::unique_ptr<mssv::audio::PassiveProducer> p=std::make_unique<Producer>(tracks[i],static_cast<std::uint16_t>(i+1));
        require(pipe.add(p)&&!p,"owned merge source");
    }
    for(int pass=0;pass<4;++pass){
        std::vector<std::uint8_t> actual(offset+request+8,0x5a),expected=actual;
        const auto limit=(tracks.size()>1?std::min<std::size_t>(request,4096):request)/2;
        std::vector<std::int32_t> sum(limit);std::size_t count=0;
        for(std::size_t i=0;i<tracks.size();++i){
            auto n=std::min(limit,tracks[i].size()-cursor[i]);count=std::max(count,n);
            for(std::size_t j=0;j<n;++j)sum[j]+=tracks[i][cursor[i]+j];
            cursor[i]+=n;
        }
        for(std::size_t i=0;i<count;++i){
            auto bits=static_cast<std::uint16_t>(std::clamp(sum[i],-32768,32767));
            expected[offset+2*i]=static_cast<std::uint8_t>(bits);
            expected[offset+2*i+1]=static_cast<std::uint8_t>(bits>>8);
        }
        auto r=pipe.read(std::span(actual).subspan(offset,request));
        require(r.success&&r.bytes==count*2&&actual==expected,"merge fixture independent bytes/canaries");
        if(tracks.empty())require(!r.meta,"empty metadata");
        else require(r.meta&&r.meta->in.sender==tracks.size(),"last source metadata");
    }
}
void merge_reference(){
    merge_fixture(0,16,{});
    merge_fixture(0,24,{{1,-2,32767,-32768}});
    merge_fixture(0,38,{std::vector<std::int16_t>(19,30000),std::vector<std::int16_t>(19,30000),std::vector<std::int16_t>(19,-30000)});
    merge_fixture(0,38,{{32767,-32768,5,-5,30000,-30000,1,2,3,4,5},{32767,-32768,-9,9,30000,-30000}});
    merge_fixture(0,8192,{std::vector<std::int16_t>(4000,11111),std::vector<std::int16_t>(3000,-22222)});
    // The native span starts at the caller offset; unlike legacy offset
    // ambiguity, no prefix outside the requested span may be modified.
    merge_fixture(4,20,{{1,-2,3,-4},{-3,4,5,-6}});
}

}
int main()
{
    try{cases();merge_reference();std::cout<<"PCM merge ABI: SIMD/tail, wrap, bounds, saturation PASS\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
