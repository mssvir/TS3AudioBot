// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_processing.h"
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
}
int main()
{
    try{cases();std::cout<<"PCM merge ABI: SIMD/tail, wrap, bounds, saturation PASS\n";return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
