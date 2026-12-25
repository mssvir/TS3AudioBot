#include "mssv/ts_quicklz_abi.h"
#include "mssv/ts_quicklz.h"
namespace {
using D = mssv::ts::QuickLzDecoder;
using E = mssv::ts::QuickLzEncoder;
int32_t result(D::Result r, uint32_t* written) noexcept
{
    *written=static_cast<uint32_t>(r.size);
    switch(r.status){
    case D::Status::ok:return 0;
    case D::Status::insufficient_space:return 1;
    case D::Status::invalid:return 2;
    case D::Status::unsupported:return 3;
    }
    return 2;
}
}
extern "C" int32_t mssv_quicklz_encode(const uint8_t* input,uint32_t size,
    uint8_t* output,uint32_t capacity,uint32_t* written)
{
    if(!written)return 2;
    *written=0;
    if((!input&&size)||(!output&&capacity))return 2;
    return result(E::encode({input,size},{output,capacity}),written);
}
extern "C" int32_t mssv_quicklz_decode(const uint8_t* input,uint32_t size,
    uint8_t* output,uint32_t capacity,uint32_t* written)
{
    if(!written)return 2;
    *written=0;
    if((!input&&size)||(!output&&capacity))return 2;
    return result(D::decode({input,size},{output,capacity}),written);
}
