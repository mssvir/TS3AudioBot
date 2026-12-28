// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017 TSLib contributors
// Port of generated ID value types. Licensed under OSL-3.0.
#pragma once
#include "mssv/native_json.h"
#include <compare>
#include <functional>
#include <type_traits>
namespace mssv::ts::catalog {
template<class Tag,class Integer>struct Id{
    static_assert(std::is_unsigned_v<Integer>);
    Integer value=0;
    constexpr Id()noexcept=default;
    explicit constexpr Id(Integer v)noexcept:value(v){}
    auto operator<=>(const Id&)const noexcept=default;
    [[nodiscard]] std::string text()const{return std::to_string(value);}
    [[nodiscard]] static std::optional<Id> parse(std::string_view s){
        Integer v=0;
        if(s.empty())return {};
        auto r=std::from_chars(s.data(),s.data()+s.size(),v);
        if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())return {};
        return Id(v);
    }
    [[nodiscard]] NativeJson json()const{return NativeJson{static_cast<std::uint64_t>(value)};}
    [[nodiscard]] static std::optional<Id> from_json(const NativeJson& j){
        if(auto p=std::get_if<std::uint64_t>(&j.value)){if(*p<=std::numeric_limits<Integer>::max())return Id(static_cast<Integer>(*p));}
        else if(auto p=std::get_if<std::int64_t>(&j.value)){if(*p>=0&&static_cast<std::uint64_t>(*p)<=std::numeric_limits<Integer>::max())return Id(static_cast<Integer>(*p));}
        else if(auto p=std::get_if<std::string>(&j.value))return parse(*p);
        return {};
    }
};
using ClientDbId=Id<struct ClientDbTag,std::uint64_t>;
using ClientId=Id<struct ClientTag,std::uint16_t>;
using ChannelId=Id<struct ChannelTag,std::uint64_t>;
using ServerGroupId=Id<struct ServerGroupTag,std::uint64_t>;
using ChannelGroupId=Id<struct ChannelGroupTag,std::uint64_t>;
inline std::string channel_path(ChannelId id){return "/"+id.text();}
struct Uid {
    std::string value;
    bool operator==(const Uid&)const noexcept=default;
    [[nodiscard]] NativeJson json()const{return NativeJson{value};}
    [[nodiscard]] static std::optional<Uid> from_json(const NativeJson& j){
        auto p=std::get_if<std::string>(&j.value);if(!p)return {};return Uid{*p};
    }
    // A syntactically valid UID is NOT proof of identity.
    [[nodiscard]] bool valid()const noexcept{
        if(value=="anonymous"||value=="serveradmin")return true;
        // A 20-byte digest has 27 base64 characters followed by one pad.
        if(value.size()!=28||value.back()!='=')return false;
        auto digit=[](char c)->int{
            if(c>='A'&&c<='Z')return c-'A';
            if(c>='a'&&c<='z')return c-'a'+26;
            if(c>='0'&&c<='9')return c-'0'+52;
            if(c=='+')return 62;
            if(c=='/')return 63;
            return -1;
        };
        for(std::size_t i=0;i<27;++i)if(digit(value[i])<0)return false;
        return (digit(value[26])&3)==0;
    }
};
} // namespace mssv::ts::catalog
