// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_API_AUTH_H
#define MSSV_NATIVE_API_AUTH_H
#include "mssv/ts_command_text.h"
#include <openssl/crypto.h>

namespace mssv::ts {
enum class ApiAuthStatus { denied,anonymous,authenticated };
struct ApiPrincipal {
    ApiAuthStatus status=ApiAuthStatus::denied;
    std::array<char,128> uid{};
    std::size_t uid_size=0;
    [[nodiscard]] std::string_view user() const noexcept {return {uid.data(),uid_size};}
};
// Trusted owner-supplied lookup. Return ONLY the currently active token
// for the exact UID, or nullopt for absent, expired, revoked or unavailable
// records. Borrowed token stays valid until authentication returns.
// No default allow, cache, database, HTTP or logging in this component.
using ActiveApiTokenLookup=std::optional<std::string_view>(*)(void*,std::string_view) noexcept;
namespace api_auth_detail {
inline int base64_value(char c) noexcept
{
    if(c>='A'&&c<='Z')return c-'A';
    if(c>='a'&&c<='z')return c-'a'+26;
    if(c>='0'&&c<='9')return c-'0'+52;
    if(c=='+')return 62;
    if(c=='/')return 63;
    return -1;
}
inline bool scheme(std::string_view s) noexcept
{
    if(s.size()!=5)return false;
    constexpr std::string_view basic="basic";
    for(std::size_t i=0;i<5;++i){
        char c=s[i];
        if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
        if(c!=basic[i])return false;
    }
    return true;
}
inline constexpr std::size_t max_decoded=385; // 128 UID + ':' + 256 token
struct Decoded {
    std::array<char,max_decoded> bytes{};
    std::size_t size=0;
    ~Decoded(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    bool push(unsigned value) noexcept
    {
        if(size==bytes.size())return false;
        bytes[size++]=static_cast<char>(value&255);return true;
    }
};
// Canonical padded RFC 4648 base64: reject whitespace, stray padding,
// nonzero pad bits, oversized output and invalid alphabet.
inline bool decode(std::string_view text,Decoded& out) noexcept
{
    if(text.empty()||text.size()%4||text.size()>516)return false;
    for(std::size_t i=0;i<text.size();i+=4){
        const int a=base64_value(text[i]),b=base64_value(text[i+1]);
        if(a<0||b<0)return false;
        if(!out.push(static_cast<unsigned>((a<<2)|(b>>4))))return false;
        const bool last=i+4==text.size();
        if(text[i+2]=='=')return last&&text[i+3]=='='&&(b&15)==0;
        const int c=base64_value(text[i+2]);
        if(c<0||!out.push(static_cast<unsigned>((b<<4)|(c>>2))))return false;
        if(text[i+3]=='=')return last&&(c&3)==0;
        const int d=base64_value(text[i+3]);
        if(d<0||!out.push(static_cast<unsigned>((c<<6)|d)))return false;
    }
    return true;
}
inline bool valid_credential(std::string_view s,std::size_t limit) noexcept
{
    if(s.empty()||s.size()>limit||!valid_command_utf8(s))return false;
    for(const unsigned char c:s)if(c<=0x20||c==0x7f)return false;
    return true;
}
}
// Header absence and present-but-invalid are distinct. Caller must reject
// duplicate Authorization headers before this boundary. Explicit anonymous
// policy applies only to absence; invalid credentials never fall back.
// Basic is only acceptable over a trusted encrypted/local transport;
// enforcement belongs to the HTTP adapter. No rights are granted here.
// The caller must separately authorize the exact command and bot scope.
[[nodiscard]] inline ApiPrincipal authenticate_native_api(
    std::optional<std::string_view> authorization,bool allow_anonymous,
    ActiveApiTokenLookup lookup,void* context=nullptr) noexcept
{
    if(!authorization)
        return {allow_anonymous?ApiAuthStatus::anonymous:ApiAuthStatus::denied};
    if(!lookup||authorization->size()>522)return {};
    const auto space=authorization->find(' ');
    if(space!=5||!api_auth_detail::scheme(authorization->substr(0,space)))return {};
    api_auth_detail::Decoded decoded;
    if(!api_auth_detail::decode(authorization->substr(space+1),decoded))return {};
    const std::string_view raw(decoded.bytes.data(),decoded.size);
    const auto colon=raw.find(':');
    if(colon==std::string_view::npos)return {};
    const auto uid=raw.substr(0,colon),token=raw.substr(colon+1);
    if(!api_auth_detail::valid_credential(uid,128)||
        !api_auth_detail::valid_credential(token,256))return {};
    const auto expected=lookup(context,uid);
    if(!expected||expected->size()!=token.size()||
        CRYPTO_memcmp(expected->data(),token.data(),token.size())!=0)return {};
    ApiPrincipal principal{ApiAuthStatus::authenticated};
    std::copy(uid.begin(),uid.end(),principal.uid.begin());
    principal.uid_size=uid.size();return principal;
}
} // namespace mssv::ts
#endif
