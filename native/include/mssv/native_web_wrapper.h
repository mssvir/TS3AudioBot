// TS3AudioBot contributors. Licensed under OSL-3.0.
// Bounded libcurl worker adapter for WebWrapper. No global initialization
// or network access on construction; launcher owns curl_global_init/cleanup.
#pragma once
#include "mssv/native_json.h"
#include "mssv/native_https_pin.h"
#include <curl/curl.h>
#include <arpa/inet.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <limits>
#include <span>
#include <atomic>
namespace mssv {
struct NativeWebRequest {
    std::string url,method="GET";
    std::vector<std::pair<std::string,std::string>> headers;
    std::string body;
    long timeout_ms=10000;
    std::size_t max_body=10*1024*1024;
    unsigned max_redirects=5;
    bool capture_redirect=false; // caller owns full re-admission of the returned hop
};
enum class NativeWebError{none,invalid,denied,timeout,cancelled,network,status,redirect,too_large,json};
struct NativeWebResponse {
    NativeWebError error=NativeWebError::invalid;
    long status=0;
    std::string body{},content_type{};
    std::optional<std::string> redirect_location{};
    std::optional<NativeJson> json()const{
        if(error!=NativeWebError::none)return {};
        auto result=NativeJsonParser::parse(body);
        if(!result||std::holds_alternative<std::nullptr_t>(result->value))return {};
        return result;
    }
};
class NativeWebWrapper {
public:
    // Trusted resolver supplies a policy-approved numeric IP for this host,
    // port and scheme. Every redirect is independently re-admitted; DNS
    // rebinding is prevented by pinning the chosen address in CURLOPT_RESOLVE.
    using Resolve=std::function<std::optional<std::string>(std::string_view,unsigned,std::string_view)>;
    using BodySink=std::function<bool(std::span<const char>)>;
private:
    using Curl=std::unique_ptr<CURL,decltype(&curl_easy_cleanup)>;
    using Url=std::unique_ptr<CURLU,decltype(&curl_url_cleanup)>;
    struct List {
        curl_slist* value=nullptr;~List(){curl_slist_free_all(value);}
        bool add(const std::string& text){auto* next=curl_slist_append(value,text.c_str());if(!next)return false;value=next;return true;}
    };
    struct Transfer {
        std::string body;std::size_t limit;bool too_large=false;
        const std::atomic_bool* cancel=nullptr;
        bool redirect_body=false;
        std::size_t redirect_bytes=0;
        const BodySink* sink=nullptr;
        std::size_t received=0;
        long response_status=0;
    };
    static bool redirect_status(long status)noexcept{return status==301||status==302||status==303||status==307||status==308;}
    static std::size_t header(char* data,std::size_t size,std::size_t count,void* context)noexcept{
        if(size&&count>std::numeric_limits<std::size_t>::max()/size)return 0;
        const auto n=size*count;auto& transfer=*static_cast<Transfer*>(context);
        const std::string_view line(data,n);
        if(line.starts_with("HTTP/")){
            const auto space=line.find(' ');
            long status=0;
            if(space!=line.npos&&line.size()>=space+4){
                const auto code=line.substr(space+1,3);
                const auto parsed=std::from_chars(code.data(),code.data()+code.size(),status);
                if(parsed.ec!=std::errc{}||parsed.ptr!=code.data()+code.size())status=0;
            }
            transfer.redirect_body=redirect_status(status);
            transfer.response_status=status;
        }
        return n;
    }
    static std::size_t write(char* data,std::size_t size,std::size_t count,void* context)noexcept{
        auto& t=*static_cast<Transfer*>(context);
        if(t.redirect_body){
            constexpr std::size_t limit=4096;
            if(size&&count>(limit-t.redirect_bytes)/size){t.too_large=true;return 0;}
            const auto n=size*count;t.redirect_bytes+=n;return n;
        }
        if(size&&count>(t.limit-t.received)/size){t.too_large=true;return 0;}
        auto n=size*count;
        try{
            if(t.sink){if(t.response_status==200&&!(*t.sink)({data,n}))return 0;}
            else t.body.append(data,n);
            t.received+=n;return n;
        }catch(...){return 0;}
    }
    static int progress(void* context,curl_off_t,curl_off_t,curl_off_t,curl_off_t)noexcept{
        auto& t=*static_cast<Transfer*>(context);return t.cancel&&t.cancel->load(std::memory_order_relaxed)?1:0;
    }
    static std::optional<std::string> part(CURLU* url,CURLUPart key,unsigned flags=0){
        char* raw=nullptr;if(curl_url_get(url,key,&raw,flags)!=CURLUE_OK)return {};
        std::unique_ptr<char,decltype(&curl_free)> owned(raw,&curl_free);return std::string(raw);
    }
    static bool header_ok(std::string_view key,std::string_view value){
        if(key.empty()||key.size()>128||value.size()>8192||value.find_first_of("\r\n")!=value.npos||value.find('\0')!=value.npos)return false;
        std::string lower;
        for(char c:key){
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'))return false;
            lower+=c>='A'&&c<='Z'?static_cast<char>(c+32):c;
        }
        return lower!="host"&&lower!="content-length"&&lower!="transfer-encoding"&&lower!="connection"&&lower!="proxy-authorization";
    }
public:
    static NativeWebResponse send(const NativeWebRequest& request,const Resolve& resolve,
        const std::atomic_bool* cancel=nullptr){
        return send_impl(request,resolve,cancel,0);
    }
    // Explicit owner-operated loopback HTTP CONNECT relay. The connection
    // target is the admitted numeric IPv4, while TLS verifies the URL host.
    static NativeWebResponse send_via_loopback_connect(const NativeWebRequest& request,const Resolve& resolve,
        const std::atomic_bool* cancel,std::uint16_t proxy_port){
        if(!proxy_port||request.max_redirects!=0)return {NativeWebError::denied};
        return send_impl(request,resolve,cancel,proxy_port);
    }
    // The trusted owner consumes only a final HTTP 200 body. Redirect/error
    // payload is never written to its media sink and no automatic hop follows.
    static NativeWebResponse send_stream(const NativeWebRequest& request,const Resolve& resolve,
        const std::atomic_bool* cancel,const BodySink& sink,std::uint16_t proxy_port=0){
        if(!sink||request.method!="GET"||!request.capture_redirect||request.max_redirects!=0||!request.body.empty())return {NativeWebError::denied};
        return send_impl(request,resolve,cancel,proxy_port,&sink);
    }
private:
    static NativeWebResponse send_impl(const NativeWebRequest& request,const Resolve& resolve,
        const std::atomic_bool* cancel,std::uint16_t proxy_port,const BodySink* sink=nullptr){
        using E=NativeWebError;using Clock=std::chrono::steady_clock;
        if(!resolve||request.url.empty()||request.url.size()>16384||request.url.find('\0')!=request.url.npos||
            request.timeout_ms<1||request.timeout_ms>60000||request.max_body>16*1024*1024||request.max_redirects>5||
            request.body.size()>2*1024*1024||request.headers.size()>64||
            (request.capture_redirect&&request.max_redirects!=0))return {E::invalid};
        if(request.method!="GET"&&request.method!="HEAD"&&request.method!="POST"&&request.method!="PUT"&&request.method!="DELETE"&&request.method!="PATCH")return {E::invalid};
        for(auto& [k,v]:request.headers)if(!header_ok(k,v))return {E::invalid};
        Url url(curl_url(),&curl_url_cleanup);if(!url||curl_url_set(url.get(),CURLUPART_URL,request.url.c_str(),0)!=CURLUE_OK)return {E::invalid};
        const auto deadline=Clock::now()+std::chrono::milliseconds(request.timeout_ms);
        for(unsigned redirect=0;redirect<=request.max_redirects;++redirect){
            if(cancel&&cancel->load(std::memory_order_relaxed))return {E::cancelled};
            auto scheme=part(url.get(),CURLUPART_SCHEME),host=part(url.get(),CURLUPART_HOST),port=part(url.get(),CURLUPART_PORT,CURLU_DEFAULT_PORT);
            if(!scheme||!host||!port||(*scheme!="http"&&*scheme!="https")||part(url.get(),CURLUPART_USER)||part(url.get(),CURLUPART_PASSWORD))return {E::denied};
            unsigned number=0;auto parsed=std::from_chars(port->data(),port->data()+port->size(),number);
            if(parsed.ec!=std::errc{}||parsed.ptr!=port->data()+port->size()||!number||number>65535)return {E::invalid};
            auto ip=resolve(*host,number,*scheme);if(!ip)return {E::denied};
            if(proxy_port&&(*scheme!="https"||number!=443||!native_https_dns_host(*host)||!native_public_ipv4(*ip)))return {E::denied};
            std::array<unsigned char,16> address{};
            bool v6=inet_pton(AF_INET6,ip->c_str(),address.data())==1;
            if(!v6&&inet_pton(AF_INET,ip->c_str(),address.data())!=1)return {E::denied};
            // For a numeric URL host, the actual destination must equal
            // the policy-approved address, not merely a resolve override.
            std::string numeric=*host;if(numeric.starts_with("[")&&numeric.ends_with("]"))numeric=numeric.substr(1,numeric.size()-2);
            std::array<unsigned char,16> literal{};
            int family=inet_pton(AF_INET,numeric.c_str(),literal.data())==1?AF_INET:inet_pton(AF_INET6,numeric.c_str(),literal.data())==1?AF_INET6:0;
            if(family&&((family==AF_INET6)!=v6||!std::equal(literal.begin(),literal.begin()+(v6?16:4),address.begin())))return {E::denied};
            auto remain=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
            if(remain<=0)return {E::timeout};
            Curl curl(curl_easy_init(),&curl_easy_cleanup);List pins,headers,connect_to;
            if(!curl)return {E::network};
            if(!family&&!pins.add(*host+":"+*port+":"+(v6?"["+*ip+"]":*ip)))return {E::network};
            if(proxy_port&&!connect_to.add(*host+":"+*port+":"+*ip+":"+*port))return {E::network};
            // Do not forward arbitrary authorization/cookies on redirects.
            if(!redirect)for(auto& [k,v]:request.headers)if(!headers.add(k+": "+v))return {E::network};
            Transfer transfer{{},request.max_body,false,cancel};
            transfer.sink=sink;
            auto* c=curl.get();
            auto set=[&](CURLoption option,auto value){return curl_easy_setopt(c,option,value)==CURLE_OK;};
            auto method=redirect?std::string("GET"):request.method;
            const auto proxy=proxy_port?"http://127.0.0.1:"+std::to_string(proxy_port):std::string{};
            if(!set(CURLOPT_CURLU,url.get())||!set(CURLOPT_RESOLVE,pins.value)||!set(CURLOPT_HTTPHEADER,headers.value)||
                !set(CURLOPT_PROXY,proxy.c_str())||!set(CURLOPT_FOLLOWLOCATION,0L)||!set(CURLOPT_NOSIGNAL,1L)||
                !set(CURLOPT_TIMEOUT_MS,static_cast<long>(remain))||!set(CURLOPT_SSL_VERIFYPEER,1L)||!set(CURLOPT_SSL_VERIFYHOST,2L)||
                !set(CURLOPT_USERAGENT,"TS3AudioBot/native")||!set(CURLOPT_CUSTOMREQUEST,method.c_str())||
                !set(CURLOPT_WRITEFUNCTION,&write)||!set(CURLOPT_WRITEDATA,&transfer)||!set(CURLOPT_NOPROGRESS,0L)||
                !set(CURLOPT_XFERINFOFUNCTION,&progress)||!set(CURLOPT_XFERINFODATA,&transfer))return {E::network};
            if(proxy_port&&(!set(CURLOPT_NOPROXY,"")||!set(CURLOPT_HTTPPROXYTUNNEL,1L)||
                !set(CURLOPT_SUPPRESS_CONNECT_HEADERS,1L)||!set(CURLOPT_PROXYAUTH,static_cast<long>(CURLAUTH_NONE))||
                !set(CURLOPT_CONNECT_TO,connect_to.value)))return {E::network};
            if(request.capture_redirect&&(!set(CURLOPT_HEADERFUNCTION,&header)||!set(CURLOPT_HEADERDATA,&transfer)))return {E::network};
            if(method=="HEAD"&&!set(CURLOPT_NOBODY,1L))return {E::network};
            if(!redirect&&!request.body.empty()&&(!set(CURLOPT_POSTFIELDS,request.body.data())||
                !set(CURLOPT_POSTFIELDSIZE_LARGE,static_cast<curl_off_t>(request.body.size()))))return {E::network};
            auto result=curl_easy_perform(c);
            if(result!=CURLE_OK)return {transfer.too_large?E::too_large:result==CURLE_OPERATION_TIMEDOUT?E::timeout:
                cancel&&cancel->load(std::memory_order_relaxed)?E::cancelled:E::network};
            long status=0;if(curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK)return {E::network};
            if(redirect_status(status)){
                if(request.capture_redirect){
                    char* next=nullptr;
                    if(curl_easy_getinfo(c,CURLINFO_REDIRECT_URL,&next)!=CURLE_OK||!next)return {E::redirect,status};
                    const std::string_view location(next);
                    if(location.empty()||location.size()>8192)return {E::redirect,status};
                    return {E::redirect,status,{},{},std::string(location)};
                }
                char* next=nullptr;if(redirect==request.max_redirects||request.method!="GET"||
                    curl_easy_getinfo(c,CURLINFO_REDIRECT_URL,&next)!=CURLE_OK||!next)return {E::redirect,status};
                if(curl_url_set(url.get(),CURLUPART_URL,next,0)!=CURLUE_OK)return {E::redirect,status};
                auto next_scheme=part(url.get(),CURLUPART_SCHEME);
                if(!next_scheme||(*scheme=="https"&&*next_scheme!="https"))return {E::denied,status};
                continue;
            }
            if(status<200||status>=300)return {E::status,status};
            char* type=nullptr;(void)curl_easy_getinfo(c,CURLINFO_CONTENT_TYPE,&type);
            return {E::none,status,std::move(transfer.body),type?std::string(type):std::string{}};
        }
        return {E::redirect};
    }
};
}
