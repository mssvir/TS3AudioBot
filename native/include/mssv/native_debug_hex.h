// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace mssv::ts {
inline std::optional<std::string> debug_to_hex(std::span<const std::uint8_t> bytes){
    if(bytes.size()>1024*1024)return {};
    constexpr char digits[]="0123456789ABCDEF";
    std::string out(bytes.size()*3,' ');
    for(std::size_t i=0;i<bytes.size();++i){out[3*i]=digits[bytes[i]>>4];out[3*i+1]=digits[bytes[i]&15];}
    return out;
}
inline std::optional<std::vector<std::uint8_t>> debug_from_hex(std::string_view text){
    if(text.size()>3*1024*1024)return {};
    auto digit=[](char c)->int{
        if(c>='0'&&c<='9')return c-'0';
        if(c>='a'&&c<='f')return c-'a'+10;
        if(c>='A'&&c<='F')return c-'A'+10;
        return -1;
    };
    std::vector<std::uint8_t> out;
    while(!text.empty()){
        if(text.front()==' '){text.remove_prefix(1);continue;}
        auto n=text.find(' ');auto token=text.substr(0,n);
        if(token.starts_with("0x")||token.starts_with("0X"))token.remove_prefix(2);
        if(token.empty())return {};
        unsigned v=0;
        for(char c:token){int d=digit(c);if(d<0||v>15)return {};v=v*16+static_cast<unsigned>(d);}
        if(out.size()>=1024*1024)return {};
        out.push_back(static_cast<std::uint8_t>(v));
        if(n==text.npos)break;
        text.remove_prefix(n+1);
    }
    return out;
}
}
