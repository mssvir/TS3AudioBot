// Licensed under OSL-3.0. Owner-pinned executable and dependency admission.
// Requires a non-root service and a pinned native kernel sandbox helper.
#pragma once
#include "mssv/native_pinned_session_library.h"
#include "mssv/native_ytdl_capture.h"
#include "mssv/native_ytdl_elf_closure.h"
#include <sys/xattr.h>

namespace mssv {
struct NativeYtdlFilePin {
    std::string path,sha256;
};

namespace ytdl_trust_detail {
inline bool immutable_directory(const struct stat& st)noexcept{
    return S_ISDIR(st.st_mode)&&st.st_uid==0&&!(st.st_mode&(S_IWGRP|S_IWOTH));
}

// Resolve each component from its parent without following symlinks. The
// directory chain and file must be controlled by the system administrator.
// Root is a trusted writer; this does not defend against root modifying a
// live installation. The deployment must stage immutable dependencies.
inline bool immutable_parents(std::string_view path){
    if(!native_pinned_detail::path_ok(path))return false;
    audio::FfmpegDescriptor parent(open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    struct stat st{};
    if(!parent||fstat(parent.get(),&st)!=0||!immutable_directory(st))return false;
    path.remove_prefix(1);
    for(auto slash=path.find('/');slash!=path.npos;slash=path.find('/')){
        const std::string component(path.substr(0,slash));
        audio::FfmpegDescriptor next(openat(parent.get(),component.c_str(),
            O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
        if(!next||fstat(next.get(),&st)!=0||!immutable_directory(st))return false;
        parent=std::move(next);
        path.remove_prefix(slash+1);
    }
    return true;
}

inline bool immutable_listing_directory(std::string_view path){
    if(!immutable_parents(path))return false;
    const std::string name(path);
    audio::FfmpegDescriptor fd(open(name.c_str(),O_PATH|O_CLOEXEC|O_NOFOLLOW));
    struct stat status{};
    return fd&&fstat(fd.get(),&status)==0&&immutable_directory(status);
}

inline audio::FfmpegDescriptor open_cookie_source(std::string_view path){
    using namespace ytdl_sandbox_detail;
    if(geteuid()==0||!cookie_source_path(path)||!immutable_parents(path))return {};
    const std::string name(path);
    audio::FfmpegDescriptor fd(open(name.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    struct stat status{};
    if(!fd||fstat(fd.get(),&status)!=0||!S_ISREG(status.st_mode)||status.st_uid!=geteuid()||status.st_nlink!=1||
        ((status.st_mode&07777)!=0400&&(status.st_mode&07777)!=0600)||status.st_size<=0||
        static_cast<std::uintmax_t>(status.st_size)>max_cookie_bytes)return {};
    return fd;
}

inline bool regular_unprivileged(const struct stat& st)noexcept{
    return native_pinned_detail::admitted(st,true)&&!(st.st_mode&(S_ISUID|S_ISGID));
}

inline bool no_file_capabilities(int fd)noexcept{
    // A present capability xattr is forbidden, including a zero-sized one.
    const auto size=fgetxattr(fd,"security.capability",nullptr,0);
    return size<0&&(errno==ENODATA||errno==ENOTSUP);
}

inline bool executable_elf(int fd,const struct stat& st)noexcept{
    std::array<unsigned char,4> magic{};
    return (st.st_mode&(S_IXUSR|S_IXGRP|S_IXOTH))&&
        pread(fd,magic.data(),magic.size(),0)==static_cast<ssize_t>(magic.size())&&
        magic==std::array<unsigned char,4>{0x7f,'E','L','F'};
}

class PinnedFile final {
    std::string path_;
    NativeVerifiedSessionImage image_;
    bool executable_;
    PinnedFile(std::string path,NativeVerifiedSessionImage image,bool executable)
        :path_(std::move(path)),image_(std::move(image)),executable_(executable){}
public:
    [[nodiscard]] const std::string& path()const noexcept{return path_;}
    [[nodiscard]] int fd()const noexcept{return image_.fd();}
    [[nodiscard]] bool unchanged()const{
        if(geteuid()==0||!image_.unchanged()||!immutable_parents(path_))return false;
        struct stat held{},named{};
        return fstat(image_.fd(),&held)==0&&lstat(path_.c_str(),&named)==0&&
            regular_unprivileged(held)&&native_pinned_detail::same(held,named)&&
            no_file_capabilities(image_.fd())&&(!executable_||
                (executable_elf(image_.fd(),held)&&faccessat(AT_FDCWD,path_.c_str(),X_OK,AT_EACCESS)==0));
    }
    [[nodiscard]] static std::optional<PinnedFile> open(const NativeYtdlFilePin& pin,bool executable){
        if(!immutable_parents(pin.path))return {};
        auto image=NativeVerifiedSessionImage::open(pin.path,pin.sha256,true);
        if(!image)return {};
        PinnedFile out(pin.path,std::move(*image),executable);
        if(!out.unchanged())return {};
        return std::optional<PinnedFile>(std::move(out));
    }
};
}

// The owner supplies exact trusted manifest pins at service initialization.
// For a Python zipapp, invoke the pinned ELF interpreter explicitly in
// isolated mode; the script's shebang and PATH are never used to select it.
// The pinned sandbox helper performs kernel confinement before extractor exec.
// Declared ELF dependencies are checked before admission; dynamic imports
// remain constrained by the exact-file rules and require qualification.
// Never accept a sandbox plan or manifest pins from a resolver request.
class NativeYtdlTrustedLaunch final {
    using File=ytdl_trust_detail::PinnedFile;
    File program_;
    std::optional<File> interpreter_;
    std::vector<File> dependencies_;
    File helper_;
    NativeYtdlSandboxProfile profile_;
    NativeYtdlProcessCapture capture_;

    NativeYtdlTrustedLaunch(File program,std::optional<File> interpreter,std::vector<File> dependencies,
        File helper,NativeYtdlSandboxProfile profile):program_(std::move(program)),interpreter_(std::move(interpreter)),
        dependencies_(std::move(dependencies)),helper_(std::move(helper)),profile_(std::move(profile)),
        capture_([path=helper_.path()](const auto& launch){
            return launch.executable==path&&ytdl_sandbox_detail::parse_plan(launch.arguments).has_value();
        },true){}
public:
    [[nodiscard]] static std::shared_ptr<const NativeYtdlTrustedLaunch> admit(const NativeYtdlFilePin& program,
        const std::optional<NativeYtdlFilePin>& interpreter,std::span<const NativeYtdlFilePin> dependencies,
        const NativeYtdlFilePin& helper,NativeYtdlSandboxProfile profile){
        using namespace ytdl_sandbox_detail;
        if(dependencies.size()>max_reads||geteuid()==0||getuid()!=geteuid()||getgid()!=getegid()||
            profile.read_paths.size()>max_reads||profile.executable_dependencies.size()>max_execs||
            !runtime_exec_path(program.path)||!runtime_exec_path(helper.path)||
            !helper.path.ends_with("/mssv_native_ytdl_sandbox")||helper.path==program.path||
            !admitted_pins(profile.pins))return {};
        if(!profile.cookie_file.empty()&&!ytdl_trust_detail::open_cookie_source(profile.cookie_file))return {};
        auto sandbox=File::open(helper,true);if(!sandbox)return {};
        auto pinned=File::open(program,!interpreter);
        if(!pinned)return {};
        std::optional<File> python;
        if(interpreter){
            if(interpreter->path==program.path||interpreter->path==helper.path||!runtime_exec_path(interpreter->path))return {};
            auto verified=File::open(*interpreter,true);
            if(!verified)return {};
            python.emplace(std::move(*verified));
        }
        // An explicitly listed directory enables only directory enumeration
        // in Landlock. Regular read/execute artifacts need independent pins.
        for(const auto& path:profile.read_paths){
            if(!runtime_read_path(path))return {};
            const bool pinned_read=std::ranges::any_of(dependencies,[&](const auto& file){return file.path==path;});
            if(!readable_device(path)&&!pinned_read&&!ytdl_trust_detail::immutable_listing_directory(path))return {};
        }
        std::vector<File> files;files.reserve(dependencies.size());
        for(const auto& dependency:dependencies){
            if(dependency.path==program.path||dependency.path==helper.path||(interpreter&&dependency.path==interpreter->path)||
                !runtime_read_path(dependency.path)||
                std::ranges::any_of(files,[&](const auto& file){return file.path()==dependency.path;}))return {};
            auto file=File::open(dependency,false);
            if(!file)return {};
            files.push_back(std::move(*file));
            if(std::ranges::find(profile.read_paths,dependency.path)==profile.read_paths.end())profile.read_paths.push_back(dependency.path);
        }
        // The ELF loader and any approved executable dependency must itself
        // be an individually verified manifest file, never only a directory.
        for(const auto& path:profile.executable_dependencies){
            if(!std::ranges::any_of(files,[&](const auto& file){return file.path()==path;}))return {};
            auto pin=std::find_if(dependencies.begin(),dependencies.end(),[&](const auto& file){return file.path==path;});
            if(pin==dependencies.end()||!File::open(*pin,true))return {};
        }
        std::vector<ytdl_trust_detail::ElfArtifact> artifacts;
        artifacts.reserve(files.size()+3);
        artifacts.push_back({sandbox->path(),sandbox->fd(),false,true});
        artifacts.push_back({pinned->path(),pinned->fd(),false,!interpreter});
        if(python)artifacts.push_back({python->path(),python->fd(),false,true});
        for(const auto& file:files)artifacts.push_back({file.path(),file.fd(),true,
            std::ranges::find(profile.executable_dependencies,file.path())!=profile.executable_dependencies.end()});
        if(!ytdl_trust_detail::admitted_elf_closure(artifacts))return {};
        const auto initial=ytdl_backend_detail::metadata_invocation(program.path,NativeYtdlOperation::search,"admission");
        if(!initial||!parse_plan(make_plan(profile,*initial,interpreter?interpreter->path:std::string{})))return {};
        return std::shared_ptr<const NativeYtdlTrustedLaunch>(new NativeYtdlTrustedLaunch(
            std::move(*pinned),std::move(python),std::move(files),std::move(*sandbox),std::move(profile)));
    }

    [[nodiscard]] NativeYtdlCapture operator()(const NativeYtdlInvocation& invocation,
        std::stop_token stop,NativeYtdlProcessCapture::Clock::time_point deadline)const{
        using S=NativeYtdlStatus;
        if(stop.stop_requested())return {S::cancelled};
        if(NativeYtdlProcessCapture::Clock::now()>=deadline)return {S::timeout};
        if(invocation.executable!=program_.path()||!ytdl_backend_detail::valid_metadata_invocation(invocation))return {S::denied};
        if(!helper_.unchanged()||!program_.unchanged()||(interpreter_&&!interpreter_->unchanged()))return {S::unavailable};
        for(const auto& file:dependencies_){
            if(stop.stop_requested())return {S::cancelled};
            if(NativeYtdlProcessCapture::Clock::now()>=deadline)return {S::timeout};
            if(!file.unchanged())return {S::unavailable};
        }
        NativeYtdlInvocation launch{helper_.path(),ytdl_sandbox_detail::make_plan(profile_,invocation,
            interpreter_?interpreter_->path():std::string{})};
        return capture_(launch,stop,deadline);
    }

    [[nodiscard]] static std::optional<NativeYtdlMetadataBackend> metadata_backend(
        std::shared_ptr<const NativeYtdlTrustedLaunch> launch,NativeYtdlMetadataBackend::Thumbnail thumbnail={},
        NativeYtdlMetadataBackend::FormatAdmit format_admit={}){
        if(!launch)return {};
        const auto executable=launch->program_.path();
        return NativeYtdlMetadataBackend(executable,[launch=std::move(launch)](const auto& invocation,auto stop,auto deadline){
            return (*launch)(invocation,stop,deadline);
        },std::move(thumbnail),std::move(format_admit));
    }
    [[nodiscard]] static bool register_with(NativeResourceResolver& resolver,
        std::shared_ptr<const NativeYtdlTrustedLaunch> launch,NativeYtdlMetadataBackend::Thumbnail thumbnail={}){
        auto backend=metadata_backend(std::move(launch),std::move(thumbnail));
        return backend&&backend->register_with(resolver);
    }
};
}
