// Licensed under OSL-3.0. Offline admission fixtures; no provider/network use.
#include "mssv/native_ytdl_trusted_launch.h"
#include <cassert>
#include <fstream>
#include <iterator>

using namespace mssv;
using namespace std::chrono_literals;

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
    using S=NativeYtdlStatus;
    assert(!immutable_parents("relative")&&!immutable_parents("/usr/../bin/true")&&
        !immutable_parents("/tmp/fixture")&&!immutable_parents("/proc/self/exe"));
    struct stat mode{};mode.st_uid=0;mode.st_mode=S_IFDIR|0755;
    assert(immutable_directory(mode));mode.st_mode|=S_IWGRP;assert(!immutable_directory(mode));
    mode.st_mode=S_IFREG|0755;mode.st_size=1;assert(regular_unprivileged(mode));
    mode.st_mode|=S_ISUID;assert(!regular_unprivileged(mode));
    mode.st_mode=S_IFREG|0755;mode.st_uid=1000;assert(!regular_unprivileged(mode));

    // Debian 12 system fixture. A digest calculated here is solely test data;
    // the service must obtain pins independently from its trusted manifest.
    const NativeYtdlFilePin fixture{"/usr/bin/true",fixture_digest("/usr/bin/true")};
    unsigned permits=0;
    NativeYtdlProcessCapture::Permit deny=[&](const auto&){++permits;return false;};
    assert(!NativeYtdlTrustedLaunch::admit(fixture,{}, {},{}));
    auto tampered=fixture;tampered.sha256[0]=tampered.sha256[0]=='0'?'1':'0';
    assert(!NativeYtdlTrustedLaunch::admit(tampered,{}, {},deny));
    auto launch=NativeYtdlTrustedLaunch::admit(fixture,{}, {},deny);
    if(geteuid()==0){assert(!launch&&permits==0);return 0;}
    assert(launch);
    std::array<NativeYtdlFilePin,1> duplicate{fixture};
    assert(!NativeYtdlTrustedLaunch::admit(fixture,{},duplicate,deny));
    const auto deadline=NativeYtdlProcessCapture::Clock::now()+2s;
    assert((*launch)({"/usr/bin/false",{}},{},deadline).status==S::denied&&permits==0);
    assert((*launch)({fixture.path,{"--exec","injected"}},{},deadline).status==S::denied&&permits==0);
    const auto invocation=ytdl_backend_detail::metadata_invocation(fixture.path,NativeYtdlOperation::single,
        "https://www.youtube.com/watch?v=abcdefghijk");
    assert(invocation&&(*launch)(*invocation,{},deadline).status==S::denied&&permits==1);
    NativeResourceResolver resolver;
    assert(NativeYtdlTrustedLaunch::register_with(resolver,launch));resolver.seal();
    NativeResolveContext context{{},deadline,[](auto){return true;}};
    assert(resolver.load(context,u"https://youtu.be/abcdefghijk").error==NativeResolveError::rejected&&permits==2);
    std::stop_source stop;stop.request_stop();
    assert((*launch)(*invocation,stop.get_token(),deadline).status==S::cancelled&&permits==2);
}
