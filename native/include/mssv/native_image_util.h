// TS3AudioBot contributors. Licensed under OSL-3.0.
// Optional MagickWand worker adapter. Global initialization and the
// installed deny-delegate/raster-only policy are launcher responsibilities.
#pragma once
#include "mssv/native_bot_values.h"
#if __has_include(<MagickWand/MagickWand.h>)
#include <MagickWand/MagickWand.h>
#else
#include <wand/MagickWand.h>
#endif
#include <algorithm>
#include <memory>
#include <span>
namespace mssv {
struct NativeImageHolder {std::vector<unsigned char> bytes;std::string mime;};
enum class NativeImageError {none,policy,unknown_format,too_large,decode,encode};
struct NativeImageResult {NativeImageError error;std::optional<NativeImageHolder> image;};
class NativeImageUtil {
    using Wand=std::unique_ptr<MagickWand,decltype(&DestroyMagickWand)>;
    static bool raster(std::string_view format)noexcept{
        return format=="BMP"||format=="BMP2"||format=="BMP3"||format=="GIF"||format=="ICO"||format=="JPEG"||
            format=="PNG"||format=="PNG8"||format=="PNG24"||format=="PNG32"||format=="PNM"||format=="PBM"||
            format=="PGM"||format=="PPM"||format=="QOI"||format=="TGA"||format=="TIFF"||format=="WEBP";
    }
    static bool check_frames(MagickWand* w){
        if(!MagickGetNumberImages(w)||MagickGetNumberImages(w)>256)return false;
        MagickResetIterator(w);std::uint64_t pixels=0;
        while(MagickNextImage(w)!=MagickFalse){
            auto width=MagickGetImageWidth(w),height=MagickGetImageHeight(w);
            if(!width||!height||width>max_image_dimension||height>max_image_dimension)return false;
            auto n=static_cast<std::uint64_t>(width)*height;
            if(n>64'000'000-pixels)return false;pixels+=n;
            std::unique_ptr<char,decltype(&MagickRelinquishMemory)> format(MagickGetImageFormat(w),&MagickRelinquishMemory);
            if(!format||!raster(format.get()))return false;
        }
        return true;
    }
public:
    // Run only once after installing the trusted ImageMagick policy and
    // before processing any data. Limit calls are process-global.
    static bool configure_limits(bool policy_admitted)noexcept{
        if(!policy_admitted)return false;
        return MagickSetResourceLimit(WidthResource,max_image_dimension)!=MagickFalse&&
            MagickSetResourceLimit(HeightResource,max_image_dimension)!=MagickFalse&&
            MagickSetResourceLimit(MemoryResource,512ull*1024*1024)!=MagickFalse&&
            MagickSetResourceLimit(MapResource,0)!=MagickFalse&&
            MagickSetResourceLimit(DiskResource,0)!=MagickFalse&&
            MagickSetResourceLimit(ThreadResource,1)!=MagickFalse;
    }
    static NativeImageResult resize(std::span<const unsigned char> data,bool policy_admitted,std::size_t max_width=320){
        using E=NativeImageError;
        if(!policy_admitted)return {E::policy,{}};
        if(data.empty())return {E::unknown_format,{}};
        if(data.size()>max_image_stream_size||!max_width||max_width>max_image_dimension)return {E::too_large,{}};
        Wand ping(NewMagickWand(),&DestroyMagickWand);
        if(!ping||MagickPingImageBlob(ping.get(),data.data(),data.size())==MagickFalse)return {E::unknown_format,{}};
        if(!check_frames(ping.get()))return {E::too_large,{}};
        ping.reset();
        Wand w(NewMagickWand(),&DestroyMagickWand);
        if(!w||MagickReadImageBlob(w.get(),data.data(),data.size())==MagickFalse)return {E::decode,{}};
        if(!check_frames(w.get()))return {E::too_large,{}};
        const bool animated=MagickGetNumberImages(w.get())>1;
        if(animated){
            Wand merged(MagickCoalesceImages(w.get()),&DestroyMagickWand);
            if(!merged||!check_frames(merged.get()))return {E::too_large,{}};w.swap(merged);
        }
        MagickResetIterator(w.get());
        while(MagickNextImage(w.get())!=MagickFalse){
            auto width=MagickGetImageWidth(w.get()),height=MagickGetImageHeight(w.get());
            if(width>max_width){
                auto h=std::max<std::size_t>(1,static_cast<std::uint64_t>(max_width)*height/width);
#if MagickLibVersion >= 0x700
                if(MagickResizeImage(w.get(),max_width,h,LanczosFilter)==MagickFalse)return {E::decode,{}};
#else
                if(MagickResizeImage(w.get(),max_width,h,LanczosFilter,1.0)==MagickFalse)return {E::decode,{}};
#endif
                if(MagickResetImagePage(w.get(),"0x0+0+0")==MagickFalse)return {E::decode,{}};
            }
            if(MagickSetImageFormat(w.get(),animated?"GIF":"JPEG")==MagickFalse)return {E::encode,{}};
            if(!animated&&MagickSetImageCompressionQuality(w.get(),75)==MagickFalse)return {E::encode,{}};
            if(MagickStripImage(w.get())==MagickFalse)return {E::encode,{}};
        }
        MagickResetIterator(w.get());if(MagickNextImage(w.get())==MagickFalse)return {E::encode,{}};
        std::size_t size=0;
        std::unique_ptr<unsigned char,decltype(&MagickRelinquishMemory)> output(
            animated?MagickGetImagesBlob(w.get(),&size):MagickGetImageBlob(w.get(),&size),&MagickRelinquishMemory);
        if(!output||!size||size>max_image_stream_size)return {E::too_large,{}};
        return {E::none,NativeImageHolder{{output.get(),output.get()+size},animated?"image/gif":"image/jpeg"}};
    }
};
}
