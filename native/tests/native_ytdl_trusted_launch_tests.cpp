// Licensed under OSL-3.0. Offline admission fixtures; no provider/network use.
#include "mssv/native_ytdl_trusted_launch.h"
#include <cassert>
#include <fstream>
#include <iterator>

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
}

int main(){
    using namespace ytdl_trust_detail;
    assert(!immutable_parents("relative")&&!immutable_parents("/usr/../bin/true")&&
        !immutable_parents("/tmp/fixture")&&!immutable_parents("/proc/self/exe"));
    assert(immutable_listing_directory("/usr/lib")&&!immutable_listing_directory("/usr/bin/true")&&
        !immutable_listing_directory("/tmp"));
    assert(!open_cookie_source("/etc/passwd")&&!open_cookie_source("/var/lib/mssv-ytdl/../cookies.txt"));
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
