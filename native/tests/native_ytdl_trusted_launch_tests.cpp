// Licensed under OSL-3.0. Offline admission fixtures; no provider/network use.
#include "mssv/native_ytdl_trusted_launch.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <linux/memfd.h>
#include <sys/syscall.h>

using namespace mssv;

namespace {
std::string fixture_digest(const std::string& path){
    std::ifstream input(path,std::ios::binary);
    assert(input);
    const std::string bytes((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
    std::array<unsigned char,32> digest{};unsigned size=0;
    assert(EVP_Digest(bytes.data(),bytes.size(),digest.data(),&size,EVP_sha256(),nullptr)==1&&size==digest.size());
    std::string hex;constexpr std::string_view digits="0123456789abcdef";
    for(auto byte:digest){hex+=digits[byte>>4];hex+=digits[byte&0x0f];}
    return hex;
}

audio::FfmpegDescriptor elf_fixture(bool library,bool malformed=false){
    constexpr std::size_t length=1024,dynamic_offset=256,string_offset=512;
    audio::FfmpegDescriptor input(static_cast<int>(syscall(SYS_memfd_create,"mssv-elf-fixture",MFD_CLOEXEC)));
    assert(input&&ftruncate(input.get(),length)==0);
    Elf64_Ehdr elf{};
    elf.e_ident[EI_MAG0]=ELFMAG0;elf.e_ident[EI_MAG1]=ELFMAG1;elf.e_ident[EI_MAG2]=ELFMAG2;elf.e_ident[EI_MAG3]=ELFMAG3;
    elf.e_ident[EI_CLASS]=ELFCLASS64;elf.e_ident[EI_DATA]=ELFDATA2LSB;elf.e_ident[EI_VERSION]=EV_CURRENT;
#if defined(__x86_64__)
    elf.e_machine=EM_X86_64;
#elif defined(__aarch64__)
    elf.e_machine=EM_AARCH64;
#endif
    elf.e_type=library?ET_DYN:ET_EXEC;elf.e_version=EV_CURRENT;elf.e_ehsize=sizeof elf;
    elf.e_phoff=sizeof elf;elf.e_phentsize=sizeof(Elf64_Phdr);elf.e_phnum=2;
    std::array<Elf64_Phdr,2> segments{};
    segments[0].p_type=PT_LOAD;segments[0].p_filesz=length;segments[0].p_memsz=length;
    segments[1].p_type=PT_DYNAMIC;segments[1].p_offset=dynamic_offset;segments[1].p_filesz=4*sizeof(Elf64_Dyn);
    std::array<Elf64_Dyn,4> dynamic{};
    constexpr char strings[]="\0fixture.so\0";
    dynamic[0].d_tag=DT_STRTAB;dynamic[0].d_un.d_ptr=string_offset;
    dynamic[1].d_tag=DT_STRSZ;dynamic[1].d_un.d_val=malformed?length:sizeof strings;
    dynamic[2].d_tag=library?DT_SONAME:DT_NEEDED;dynamic[2].d_un.d_val=1;
    dynamic[3].d_tag=DT_NULL;
    assert(pwrite(input.get(),&elf,sizeof elf,0)==static_cast<ssize_t>(sizeof elf));
    assert(pwrite(input.get(),segments.data(),sizeof segments,elf.e_phoff)==static_cast<ssize_t>(sizeof segments));
    assert(pwrite(input.get(),dynamic.data(),sizeof dynamic,dynamic_offset)==static_cast<ssize_t>(sizeof dynamic));
    assert(pwrite(input.get(),strings,sizeof strings,string_offset)==static_cast<ssize_t>(sizeof strings));
    return input;
}
}

int main(){
    using namespace ytdl_trust_detail;
    assert(!immutable_parents("relative")&&!immutable_parents("/usr/../bin/true")&&
        !immutable_parents("/tmp/fixture")&&!immutable_parents("/proc/self/exe"));
    assert(immutable_listing_directory("/usr/lib")&&!immutable_listing_directory("/usr/bin/true")&&
        !immutable_listing_directory("/tmp"));
    assert(!open_cookie_source("/etc/passwd")&&!open_cookie_source("/var/lib/mssv-ytdl/../cookies.txt"));
    auto executable=elf_fixture(false),library=elf_fixture(true),malformed=elf_fixture(false,true);
    auto refs=inspect_elf(executable.get(),1024);assert(refs&&refs->needed==std::vector<std::string>{"fixture.so"});
    assert(!inspect_elf(malformed.get(),1024));
    const std::array<ElfArtifact,2> closure{{{"/fixture/program",executable.get(),false,true},
        {"/fixture/library.so.1",library.get(),true,false}}};
    assert(admitted_elf_closure(closure));
    assert(!admitted_elf_closure(std::span(closure).first(1)));
    const std::array<ElfArtifact,3> ambiguous{{closure[0],closure[1],{"/fixture/second.so.1",library.get(),true,false}}};
    assert(!admitted_elf_closure(ambiguous));
    struct stat mode{};mode.st_uid=0;mode.st_mode=S_IFDIR|0755;
    assert(immutable_directory(mode));mode.st_mode|=S_IWGRP;assert(!immutable_directory(mode));
    mode.st_mode=S_IFREG|0755;mode.st_size=1;assert(regular_unprivileged(mode));
    mode.st_mode|=S_ISUID;assert(!regular_unprivileged(mode));
    mode.st_mode=S_IFREG|0755;mode.st_uid=1000;assert(!regular_unprivileged(mode));

    // Debian 12 system fixture. A digest calculated here is solely test data;
    // the service must obtain pins independently from its trusted manifest.
    const NativeYtdlFilePin fixture{"/usr/bin/true",fixture_digest("/usr/bin/true")};
    NativeYtdlSandboxProfile profile;profile.pins.push_back({"www.youtube.com","93.184.216.34"});
    assert(!NativeYtdlTrustedLaunch::admit(fixture,{}, {},{},profile));
    assert(!NativeYtdlTrustedLaunch::admit(fixture,{}, {},fixture,profile)); // no generic ELF as sandbox helper
    auto tampered=fixture;tampered.sha256[0]=tampered.sha256[0]=='0'?'1':'0';
    assert(!PinnedFile::open(tampered,true));
    auto pinned=PinnedFile::open(fixture,true);
    if(geteuid()==0){assert(!pinned);return 0;}
    assert(pinned&&pinned->unchanged());
    const auto invocation=ytdl_backend_detail::metadata_invocation(fixture.path,NativeYtdlOperation::single,
        "https://www.youtube.com/watch?v=abcdefghijk");
    assert(invocation);
    auto args=ytdl_sandbox_detail::make_plan(profile,*invocation,{});
    assert(ytdl_sandbox_detail::parse_plan(args));
    args.insert(args.end()-2,"--exec");assert(!ytdl_sandbox_detail::parse_plan(args));
}
