// Licensed under OSL-3.0. Strict DNS name and public numeric IPv4 admission.
#pragma once
#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <string>
#include <string_view>

namespace mssv {
inline bool native_https_dns_host(std::string_view host) noexcept {
    if(host.empty()||host.size()>253||host.find('.')==host.npos)return false;
    for(;;){
        const auto dot=host.find('.');
        const auto label=host.substr(0,dot);
        if(label.empty()||label.size()>63||label.front()=='-'||label.back()=='-'||
            !std::ranges::all_of(label,[](char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-';}))
            return false;
        if(dot==host.npos)return std::ranges::all_of(label,[](char c){return c>='a'&&c<='z';});
        host.remove_prefix(dot+1);
    }
}

inline bool native_public_ipv4(std::string_view ip) {
    if(ip.empty()||ip.size()>15||ip.find('\0')!=ip.npos)return false;
    std::array<unsigned char,4> a{};
    const std::string text(ip);
    if(inet_pton(AF_INET,text.c_str(),a.data())!=1)return false;
    return a[0]!=0&&a[0]!=10&&a[0]!=127&&a[0]<224&&
        !(a[0]==100&&a[1]>=64&&a[1]<=127)&&!(a[0]==169&&a[1]==254)&&
        !(a[0]==172&&a[1]>=16&&a[1]<=31)&&
        !(a[0]==192&&(a[1]==0||a[1]==168||(a[1]==88&&a[2]==99)))&&
        !(a[0]==198&&(a[1]==18||a[1]==19||(a[1]==51&&a[2]==100)))&&
        !(a[0]==203&&a[1]==0&&a[2]==113);
}
}
