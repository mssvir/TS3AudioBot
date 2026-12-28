// Licensed under OSL-3.0. Linux file admission for daemon playback.
#pragma once
#include "mssv/native_ffmpeg_process.h"
#include <cstdio>
#include <fcntl.h>
#include <linux/openat2.h>
#include <memory>
#include <sys/stat.h>
#include <sys/syscall.h>

namespace mssv::audio {
class LocalMediaFile {
public:
    static constexpr std::size_t max_path=240;

    [[nodiscard]] static std::optional<LocalMediaFile> parse(std::string_view path)
    {
        if(path.empty()||path.size()>max_path)return {};
        for(const unsigned char c:path){
            if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||
                c==' '||c=='.'||c=='/')continue;
            return {};
        }
        auto rest=path;
        for(;;){
            const auto slash=rest.find('/');
            const auto part=rest.substr(0,slash);
            if(part.empty()||part=="."||part=="..")return {};
            if(slash==rest.npos)break;
            rest.remove_prefix(slash+1);
        }
        if(rest.ends_with(".wav"))return LocalMediaFile(path,FfmpegFileFormat::wav);
        if(rest.ends_with(".mp3"))return LocalMediaFile(path,FfmpegFileFormat::mp3);
        if(rest.ends_with(".flac"))return LocalMediaFile(path,FfmpegFileFormat::flac);
        if(rest.ends_with(".ogg"))return LocalMediaFile(path,FfmpegFileFormat::ogg);
        return {};
    }
    [[nodiscard]] const std::string& path() const noexcept {return path_;}
    [[nodiscard]] FfmpegFileFormat format() const noexcept {return format_;}
private:
    LocalMediaFile(std::string_view path,FfmpegFileFormat format):path_(path),format_(format){}
    std::string path_;
    FfmpegFileFormat format_;
};

class LocalMediaRoot {
public:
    [[nodiscard]] static std::shared_ptr<const LocalMediaRoot> adopt(int inherited)
    {
        FfmpegDescriptor dir(fcntl(inherited,F_DUPFD_CLOEXEC,3));
        struct stat st{};
        if(!dir||fstat(dir.get(),&st)!=0||!S_ISDIR(st.st_mode))return {};
        auto probe=pin(dir.get(),".");
        if(!probe)return {};
        return std::shared_ptr<const LocalMediaRoot>(new LocalMediaRoot(std::move(dir)));
    }

    // Called on the existing decoder worker. Resolve once under the directory
    // descriptor, then open the pinned regular file by descriptor identity.
    [[nodiscard]] FfmpegDescriptor open_file(const LocalMediaFile& file) const noexcept
    {
        const auto pinned=pin(dir_.get(),file.path().c_str());
        struct stat st{};
        if(!pinned||fstat(pinned.get(),&st)!=0||!S_ISREG(st.st_mode)||st.st_nlink!=1)
            return FfmpegDescriptor{};
        char path[40]{};
        const auto size=std::snprintf(path,sizeof path,"/proc/self/fd/%d",pinned.get());
        if(size<=0||static_cast<std::size_t>(size)>=sizeof path)return FfmpegDescriptor{};
        FfmpegDescriptor input(::open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOCTTY));
        if(input&&input.get()<3)return FfmpegDescriptor(fcntl(input.get(),F_DUPFD_CLOEXEC,3));
        return input;
    }
private:
    [[nodiscard]] static FfmpegDescriptor pin(int dir,const char* path) noexcept
    {
        open_how how{};
        how.flags=O_PATH|O_CLOEXEC;
        how.resolve=RESOLVE_BENEATH|RESOLVE_NO_XDEV|RESOLVE_NO_SYMLINKS;
        return FfmpegDescriptor(static_cast<int>(syscall(SYS_openat2,dir,path,&how,sizeof how)));
    }
    explicit LocalMediaRoot(FfmpegDescriptor dir) noexcept:dir_(std::move(dir)){}
    FfmpegDescriptor dir_;
};

struct LocalMediaInput {
    std::shared_ptr<const LocalMediaRoot> root;
    LocalMediaFile file;
    std::int64_t offset_ms=0;
};
}
