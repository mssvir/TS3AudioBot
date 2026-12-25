// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_HTTP_READ_REQUEST_H
#define MSSV_NATIVE_HTTP_READ_REQUEST_H
#include "mssv/native_bot_route.h"

namespace mssv::ts {
enum class HttpReadStatus { incomplete,ready,malformed,too_large };
struct HttpReadRequest {
    HttpReadStatus status=HttpReadStatus::incomplete;
    std::string_view method{},target{};
    std::optional<std::string_view> authorization{};
};
namespace http_read_detail {
inline bool token_char(unsigned char c) noexcept
{
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
        c==0x60||std::string_view("!#$%&'*+-.^_|~").find(static_cast<char>(c))!=std::string_view::npos;
}
inline bool token(std::string_view s) noexcept
{
    if(s.empty())return false;
    for(const unsigned char c:s)if(!token_char(c))return false;
    return true;
}
inline bool equal_header(std::string_view a,std::string_view b) noexcept
{
    if(a.size()!=b.size())return false;
    for(std::size_t i=0;i<a.size();++i){
        auto c=a[i];if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
        if(c!=b[i])return false;
    }
    return true;
}
inline std::string_view trim(std::string_view s) noexcept
{
    while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);
    while(!s.empty()&&(s.back()==' '||s.back()=='\t'))s.remove_suffix(1);
    return s;
}
}
// Bounded HTTP/1.1 header-only request framing for the read API.
// No socket, proxy normalization, TLS, logging, body, upgrade, keepalive
// or pipelining. The eventual transport must close after one response,
// never reinterpret trailing bytes, enforce a read deadline and keep
// the raw buffer private/wipe it after use (Authorization borrows it).
// Caller supplies the entire accumulated prefix on each invocation.
// Ready views borrow the unchanged prefix; incomplete/error returns
// no credential or request views. This is not a general HTTP parser.
inline constexpr std::size_t native_http_read_limit=8192;
[[nodiscard]] inline HttpReadRequest parse_native_http_read_request(
    std::string_view bytes) noexcept
{
    using S=HttpReadStatus;
    using namespace http_read_detail;
    if(bytes.size()>native_http_read_limit)return {S::too_large};
    for(std::size_t i=0;i<bytes.size();++i){
        const auto c=static_cast<unsigned char>(bytes[i]);
        if(c=='\r'){
            if(i+1<bytes.size()&&bytes[i+1]!='\n')return {S::malformed};
        }else if(c=='\n'){
            if(!i||bytes[i-1]!='\r')return {S::malformed};
        }else if((c<0x20&&c!='\t')||c>=0x7f)return {S::malformed};
    }
    const auto end=bytes.find("\r\n\r\n");
    if(end==std::string_view::npos)
        return {bytes.size()==native_http_read_limit?S::too_large:S::incomplete};
    if(end+4!=bytes.size())return {S::malformed};
    const auto line_end=bytes.find("\r\n");
    const auto request_line=bytes.substr(0,line_end);
    const auto first=request_line.find(' ');
    if(first==std::string_view::npos)return {S::malformed};
    const auto second=request_line.find(' ',first+1);
    if(second==std::string_view::npos||request_line.substr(second+1)!="HTTP/1.1")
        return {S::malformed};
    const auto method=request_line.substr(0,first);
    const auto target=request_line.substr(first+1,second-first-1);
    if(!token(method)||method.size()>16||target.empty()||target.front()!='/'||
        target.size()>1024)return {S::malformed};
    for(const unsigned char c:target)if(c<=0x20)return {S::malformed};
    bool host=false,length=false;
    std::optional<std::string_view> auth;
    std::size_t count=0,pos=line_end+2;
    while(pos<end+2){
        if(++count>64)return {S::too_large};
        const auto stop=bytes.find("\r\n",pos);
        const auto line=bytes.substr(pos,stop-pos);pos=stop+2;
        const auto colon=line.find(':');
        if(colon==std::string_view::npos||!token(line.substr(0,colon)))
            return {S::malformed};
        const auto name=line.substr(0,colon),value=trim(line.substr(colon+1));
        if(equal_header(name,"host")){
            if(host||value.empty()||value.size()>256)return {S::malformed};
            for(const auto c:value)if(c==' '||c=='\t'||c==','||c=='/'||c=='\\'||c=='@')
                return {S::malformed};
            host=true;
        }else if(equal_header(name,"authorization")){
            if(auth||value.size()>522)return {S::malformed};
            auth=value;
        }else if(equal_header(name,"content-length")){
            if(length||value!="0")return {S::malformed};
            length=true;
        }else if(equal_header(name,"transfer-encoding")||
            equal_header(name,"expect")||equal_header(name,"upgrade")||
            equal_header(name,"trailer")||equal_header(name,"proxy-authorization")){
            return {S::malformed};
        }
        // Other headers are ignored, never used as identity/route inputs.
    }
    if(!host)return {S::malformed};
    return {S::ready,method,target,auth};
}
} // namespace mssv::ts
#endif
