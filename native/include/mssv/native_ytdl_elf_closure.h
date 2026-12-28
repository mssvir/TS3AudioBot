// Licensed under OSL-3.0. Bounded static ELF dependency admission for the
// pinned external YouTube compatibility profile. No loader or program exec.
#pragma once
#include "mssv/native_pinned_session_library.h"
#include <elf.h>
#include <span>
#include <vector>

namespace mssv::ytdl_trust_detail {
struct ElfReferences {
    std::string interpreter,soname;
    std::vector<std::string> needed;
};
struct ElfArtifact {
    std::string_view path;
    int fd;
    bool dependency,executable;
};

inline bool read_elf_bytes(int fd,std::uint64_t size,std::uint64_t offset,void* destination,std::size_t count)noexcept{
    if(offset>size||count>size-offset)return false;
    auto* out=static_cast<char*>(destination);
    std::size_t done=0;
    while(done<count){
        const auto n=pread(fd,out+done,count-done,static_cast<off_t>(offset+done));
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        done+=static_cast<std::size_t>(n);
    }
    return true;
}

// Only supported Linux ELF64 images are admitted. All tables and strings
// must be backed by bytes in the held, hash-verified regular file.
inline std::optional<ElfReferences> inspect_elf(int fd,std::uint64_t size){
#if defined(__x86_64__)
    constexpr auto machine=EM_X86_64;
#elif defined(__aarch64__)
    constexpr auto machine=EM_AARCH64;
#else
    constexpr auto machine=EM_NONE;
    return {};
#endif
    constexpr std::size_t max_segments=128,max_dynamic_entries=4096,max_names=128,max_name=256;
    if(size>native_pinned_detail::max_image)return {};
    Elf64_Ehdr header{};
    if(!read_elf_bytes(fd,size,0,&header,sizeof header)||
        header.e_ident[EI_MAG0]!=ELFMAG0||header.e_ident[EI_MAG1]!=ELFMAG1||
        header.e_ident[EI_MAG2]!=ELFMAG2||header.e_ident[EI_MAG3]!=ELFMAG3||
        header.e_ident[EI_CLASS]!=ELFCLASS64||header.e_ident[EI_DATA]!=ELFDATA2LSB||
        header.e_ident[EI_VERSION]!=EV_CURRENT||header.e_version!=EV_CURRENT||header.e_machine!=machine||
        (header.e_type!=ET_EXEC&&header.e_type!=ET_DYN)||header.e_ehsize!=sizeof header||
        header.e_phentsize!=sizeof(Elf64_Phdr)||!header.e_phnum||header.e_phnum>max_segments)return {};
    std::array<Elf64_Phdr,max_segments> segments{};
    if(!read_elf_bytes(fd,size,header.e_phoff,segments.data(),header.e_phnum*sizeof(Elf64_Phdr)))return {};
    const auto headers=std::span(segments.data(),header.e_phnum);
    ElfReferences out;
    const Elf64_Phdr* dynamic=nullptr;
    bool load=false;
    for(const auto& segment:headers){
        if(segment.p_offset>size||segment.p_filesz>size-segment.p_offset)return {};
        if(segment.p_type==PT_LOAD){if(segment.p_filesz>segment.p_memsz)return {};load=true;}
        if(segment.p_type==PT_INTERP){
            if(!out.interpreter.empty()||segment.p_filesz<2||segment.p_filesz>4096)return {};
            std::string path(static_cast<std::size_t>(segment.p_filesz),'\0');
            if(!read_elf_bytes(fd,size,segment.p_offset,path.data(),path.size())||path.back()!='\0')return {};
            path.pop_back();if(!native_pinned_detail::path_ok(path))return {};
            out.interpreter=std::move(path);
        }else if(segment.p_type==PT_DYNAMIC){
            if(dynamic||!segment.p_filesz||segment.p_filesz%sizeof(Elf64_Dyn)||
                segment.p_filesz/sizeof(Elf64_Dyn)>max_dynamic_entries)return {};
            dynamic=&segment;
        }
    }
    if(!load)return {};
    if(!dynamic){if(!out.interpreter.empty())return {};return out;}
    std::vector<Elf64_Dyn> entries(static_cast<std::size_t>(dynamic->p_filesz/sizeof(Elf64_Dyn)));
    if(!read_elf_bytes(fd,size,dynamic->p_offset,entries.data(),entries.size()*sizeof(Elf64_Dyn)))return {};
    std::optional<std::uint64_t> strtab,strsize,soname;
    std::vector<std::uint64_t> names;
    bool ended=false;
    for(const auto& entry:entries){
        if(entry.d_tag==DT_NULL){ended=true;break;}
        switch(entry.d_tag){
        case DT_STRTAB:if(strtab)return {};strtab=entry.d_un.d_ptr;break;
        case DT_STRSZ:if(strsize)return {};strsize=entry.d_un.d_val;break;
        case DT_SONAME:if(soname)return {};soname=entry.d_un.d_val;break;
        case DT_NEEDED:
            if(names.size()>=max_names)return {};
            names.push_back(entry.d_un.d_val);break;
        default:break;
        }
    }
    if(!ended)return {};
    if(names.empty()&&!soname)return out;
    if(!strtab||!strsize||!*strsize)return {};
    std::optional<std::uint64_t> strings;
    for(const auto& segment:headers){
        if(segment.p_type!=PT_LOAD||*strtab<segment.p_vaddr)continue;
        const auto delta=*strtab-segment.p_vaddr;
        if(delta>segment.p_filesz||*strsize>segment.p_filesz-delta)continue;
        if(strings)return {}; // ambiguous virtual-to-file mapping
        strings=segment.p_offset+delta;
    }
    if(!strings)return {};
    const auto name=[&](std::uint64_t offset)->std::optional<std::string>{
        if(offset>=*strsize)return {};
        std::array<char,max_name+1> value{};
        const auto count=static_cast<std::size_t>(std::min<std::uint64_t>(value.size(),*strsize-offset));
        if(!read_elf_bytes(fd,size,*strings+offset,value.data(),count))return {};
        const auto end=std::find(value.begin(),value.begin()+static_cast<std::ptrdiff_t>(count),'\0');
        if(end==value.begin()||end==value.begin()+static_cast<std::ptrdiff_t>(count)||
            !std::all_of(value.begin(),end,[](unsigned char ch){return ch>32&&ch<127&&ch!='/'&&ch!='\\';}))return {};
        return std::string(value.begin(),end);
    };
    if(soname){auto value=name(*soname);if(!value)return {};out.soname=std::move(*value);}
    for(auto offset:names){auto value=name(offset);if(!value)return {};out.needed.push_back(std::move(*value));}
    return out;
}

// Validate the declared transitive DT_NEEDED graph without executing ld.so
// or using ldd/PATH. Actual loader search order, dlopen and language-level
// imports still require the existing kernel read allowlist and qualification.
inline bool admitted_elf_closure(std::span<const ElfArtifact> artifacts){
    if(artifacts.empty())return false;
    struct Image {const ElfArtifact* artifact;ElfReferences refs;};
    std::vector<Image> images;images.reserve(artifacts.size());
    for(const auto& artifact:artifacts){
        struct stat st{};
        if(fstat(artifact.fd,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<=0||
            static_cast<std::uintmax_t>(st.st_size)>native_pinned_detail::max_image)return false;
        const auto size=static_cast<std::uint64_t>(st.st_size);
        std::array<unsigned char,4> magic{};
        if(size>=magic.size()&&!read_elf_bytes(artifact.fd,size,0,magic.data(),magic.size()))return false;
        if(magic!=std::array<unsigned char,4>{ELFMAG0,ELFMAG1,ELFMAG2,ELFMAG3}){
            if(artifact.executable)return false;
            continue;
        }
        auto refs=inspect_elf(artifact.fd,size);if(!refs)return false;
        images.push_back({&artifact,std::move(*refs)});
    }
    if(images.empty())return false;
    for(const auto& image:images){
        if(!image.refs.interpreter.empty()){
            // PT_INTERP may use the distribution's /lib64 symlink. The
            // resolved inode must be the same individually pinned loader.
            struct stat named{};
            if(stat(image.refs.interpreter.c_str(),&named)!=0||!std::ranges::any_of(images,[&](const auto& candidate){
                struct stat held{};
                return candidate.artifact->dependency&&candidate.artifact->executable&&
                    fstat(candidate.artifact->fd,&held)==0&&native_pinned_detail::same(named,held);
            }))return false;
        }
        for(const auto& needed:image.refs.needed){
            const auto matches=std::ranges::count_if(images,[&](const auto& candidate){
                if(!candidate.artifact->dependency)return false;
                const auto path=candidate.artifact->path;
                const auto basename=path.substr(path.find_last_of('/')+1);
                return candidate.refs.soname==needed||basename==needed;
            });
            if(matches!=1)return false;
        }
    }
    return true;
}
}
