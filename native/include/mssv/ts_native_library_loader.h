// TSLib contributors. Licensed under OSL-3.0.
// Linux native library admission. No search of working directories,
// arbitrary user filenames or unpinned library fallback.
#pragma once
#include "mssv/native_pinned_session_library.h"
#include <span>
namespace mssv::ts {
class NativeLibraryLoader {
    NativeVerifiedSessionImage image_;
    void* handle_=nullptr;
    explicit NativeLibraryLoader(NativeVerifiedSessionImage image):image_(std::move(image)){}
public:
    NativeLibraryLoader(const NativeLibraryLoader&)=delete;
    NativeLibraryLoader& operator=(const NativeLibraryLoader&)=delete;
    ~NativeLibraryLoader(){if(handle_)dlclose(handle_);}
    static constexpr std::string_view arch_folder()noexcept{
        return sizeof(void*)==8?"x64":sizeof(void*)==4?"x86":"xOther";
    }
    static std::unique_ptr<NativeLibraryLoader> load(std::string_view path,std::string_view sha256,
        std::span<const std::string> symbols,bool service){
        if(symbols.empty()||symbols.size()>128)return {};
        for(auto& s:symbols)if(s.empty()||s.size()>128||s.find('\0')!=s.npos)return {};
        auto image=NativeVerifiedSessionImage::open(path,sha256,service);if(!image)return {};
        auto result=std::unique_ptr<NativeLibraryLoader>(new NativeLibraryLoader(std::move(*image)));
        if(!result->image_.unchanged())return {};
        auto fdpath="/proc/self/fd/"+std::to_string(result->image_.fd());
        result->handle_=dlopen(fdpath.c_str(),RTLD_NOW|RTLD_LOCAL);
        if(!result->handle_||!result->image_.unchanged())return {};
        for(auto& symbol:symbols)if(!result->symbol(symbol.c_str()))return {};
        return result;
    }
    void* symbol(const char* name)const noexcept{return handle_&&name?dlsym(handle_,name):nullptr;}
};
}
