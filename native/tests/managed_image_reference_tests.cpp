// Licensed under OSL-3.0. Optional raster worker source fixture.
// Only run inside a launcher-admitted ImageMagick raster-only/deny-delegate
// policy. This test never treats an arbitrary image as trusted.
#include "mssv/native_image_util.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
using namespace mssv;
namespace {
using Wand=std::unique_ptr<MagickWand,decltype(&DestroyMagickWand)>;
Wand ppm(unsigned w,unsigned h,unsigned char value){
    auto head="P6\n"+std::to_string(w)+" "+std::to_string(h)+"\n255\n";
    std::vector<unsigned char> data(head.begin(),head.end());
    data.resize(data.size()+w*h*3,value);
    Wand out(NewMagickWand(),&DestroyMagickWand);
    assert(out&&MagickReadImageBlob(out.get(),data.data(),data.size())!=MagickFalse);
    return out;
}
std::vector<unsigned char> blob(MagickWand* w,bool multiple=false){
    std::size_t n=0;
    std::unique_ptr<unsigned char,decltype(&MagickRelinquishMemory)> p(
        multiple?MagickGetImagesBlob(w,&n):MagickGetImageBlob(w,&n),&MagickRelinquishMemory);
    assert(p&&n);return {p.get(),p.get()+n};
}
Wand read_result(const NativeImageResult& result,std::string_view mime){
    assert(result.error==NativeImageError::none&&result.image&&result.image->mime==mime);
    Wand out(NewMagickWand(),&DestroyMagickWand);
    assert(out&&MagickReadImageBlob(out.get(),result.image->bytes.data(),result.image->bytes.size())!=MagickFalse);
    return out;
}
void dimensions(MagickWand* w,unsigned width,unsigned height){
    assert(MagickGetImageWidth(w)==width&&MagickGetImageHeight(w)==height);
}
void cases(){
    assert(!NativeImageUtil::configure_limits(false));
    assert(NativeImageUtil::resize({},false).error==NativeImageError::policy);
    assert(NativeImageUtil::configure_limits(true));
    for(auto width:{640u,80u}){
        auto w=ppm(width,width/2,0x80);
        assert(MagickSetImageFormat(w.get(),"PNG")!=MagickFalse);
        auto result=read_result(NativeImageUtil::resize(blob(w.get()),true),"image/jpeg");
        auto expected=std::min(width,320u);dimensions(result.get(),expected,expected/2);
    }
    for(auto type:{"JPEG","BMP","WEBP","TIFF","GIF","PPM","QOI"}){
        auto w=ppm(64,32,0x80);
        assert(MagickSetImageFormat(w.get(),type)!=MagickFalse);
        auto result=read_result(NativeImageUtil::resize(blob(w.get()),true),"image/jpeg");
        dimensions(result.get(),64,32);
    }
    auto first=ppm(640,320,0x20),second=ppm(640,320,0xe0);
    for(auto* frame:{first.get(),second.get()})assert(MagickSetImageFormat(frame,"GIF")!=MagickFalse);
    assert(MagickSetImageDelay(first.get(),12)!=MagickFalse&&MagickSetImageDelay(second.get(),24)!=MagickFalse);
    assert(MagickAddImage(first.get(),second.get())!=MagickFalse);
    MagickResetIterator(first.get());assert(MagickNextImage(first.get())!=MagickFalse);
    auto gif=read_result(NativeImageUtil::resize(blob(first.get(),true),true),"image/gif");
    assert(MagickGetNumberImages(gif.get())==2);
    MagickResetIterator(gif.get());
    for(unsigned delay:{12u,24u}){assert(MagickNextImage(gif.get())!=MagickFalse);assert(MagickGetImageDelay(gif.get())==delay);}
    Wand coalesced(MagickCoalesceImages(gif.get()),&DestroyMagickWand);
    assert(coalesced);MagickResetIterator(coalesced.get());
    while(MagickNextImage(coalesced.get())!=MagickFalse)dimensions(coalesced.get(),320,160);
    for(std::string_view input:{"","not an image","<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'/>"}){
        std::vector<unsigned char> data(input.begin(),input.end());
        assert(!NativeImageUtil::resize(data,true).image);
    }
    std::string header="P6\n10001 1\n255\n";
    std::vector<unsigned char> wide(header.begin(),header.end());wide.resize(wide.size()+10001*3);
    assert(!NativeImageUtil::resize(wide,true).image);
    assert(!NativeImageUtil::resize(std::vector<unsigned char>(10000001),true).image);
}
}
int main(){
    // Explicit isolated worker policy approval, not automatic detection.
    auto* admitted=std::getenv("MSSV_TEST_RASTER_POLICY_ADMITTED");
    if(!admitted||std::string_view(admitted)!="1"){std::cout<<"raster policy admission required\n";return 77;}
    MagickWandGenesis();cases();MagickWandTerminus();return 0;
}
