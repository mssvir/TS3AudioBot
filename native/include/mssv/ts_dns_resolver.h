// TSLib contributors. Licensed under OSL-3.0.
// Blocking DNS worker adapter. Do not execute on the shared owner reactor.
// No hardcoded external resolvers; the host DNS configuration is used.
#pragma once
#include <arpa/inet.h>
#include <netdb.h>
#include <resolv.h>
#include <arpa/nameser.h>
#include <array>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace mssv::ts {
struct NativeEndpoint {std::string ip;std::uint16_t port;};
struct NativeAddress {std::string host;std::uint16_t port;bool explicit_port=false,numeric=false;};
inline std::optional<NativeAddress> parse_native_address(std::string_view input,std::uint16_t fallback=9987){
    if(input.empty()||input.size()>1024||!fallback)return {};
    for(unsigned char c:input)if(c<=32||c>=127||c=='/'||c=='?'||c=='#'||c=='@'||c=='\\'||c=='%')return {};
    std::string_view host=input,port;
    bool specified=false;
    if(input.front()=='['){
        auto end=input.find(']');if(end==input.npos)return {};host=input.substr(1,end-1);
        auto tail=input.substr(end+1);if(!tail.empty()){if(tail.front()!=':')return {};port=tail.substr(1);specified=true;}
    }else if(std::count(input.begin(),input.end(),':')==1){
        auto pos=input.find(':');host=input.substr(0,pos);port=input.substr(pos+1);specified=true;
    }
    unsigned parsed=fallback;
    if(specified){
        if(port.empty())return {};auto r=std::from_chars(port.data(),port.data()+port.size(),parsed);
        if(r.ec!=std::errc{}||r.ptr!=port.data()+port.size()||!parsed||parsed>65535)return {};
    }
    if(host.empty()||host.size()>253)return {};
    std::string name(host);std::array<unsigned char,16> address{};
    bool numeric=inet_pton(AF_INET,name.c_str(),address.data())==1||inet_pton(AF_INET6,name.c_str(),address.data())==1;
    if(!numeric){
        if(input.front()=='[')return {};
        for(char& c:name){
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c=='_'))return {};
            if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
        }
        if(name.starts_with(".")||name.find("..")!=name.npos)return {};
    }
    return NativeAddress{std::move(name),static_cast<std::uint16_t>(parsed),specified,numeric};
}
inline std::vector<NativeEndpoint> native_dns_addresses(std::string_view host,std::uint16_t port){
    std::vector<NativeEndpoint> out;if(host.empty()||host.size()>253||!port)return out;
    addrinfo hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;
    addrinfo* raw=nullptr;std::string name(host);
    if(getaddrinfo(name.c_str(),nullptr,&hints,&raw)!=0)return out;
    std::unique_ptr<addrinfo,decltype(&freeaddrinfo)> list(raw,&freeaddrinfo);
    for(auto* a=raw;a&&out.size()<32;a=a->ai_next){
        std::array<char,INET6_ADDRSTRLEN> text{};const void* ip=nullptr;
        if(a->ai_family==AF_INET&&a->ai_addrlen>=sizeof(sockaddr_in))ip=&reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr;
        else if(a->ai_family==AF_INET6&&a->ai_addrlen>=sizeof(sockaddr_in6))ip=&reinterpret_cast<sockaddr_in6*>(a->ai_addr)->sin6_addr;
        if(!ip||!inet_ntop(a->ai_family,ip,text.data(),text.size()))continue;
        if(std::none_of(out.begin(),out.end(),[&](auto& e){return e.ip==text.data();}))out.push_back({text.data(),port});
    }return out;
}
struct NativeSrvRecord {std::string host;std::uint16_t port,priority,weight;};
inline std::vector<NativeSrvRecord> native_dns_srv(std::string_view name){
    std::vector<NativeSrvRecord> out;
    if(name.empty()||name.size()>253)return out;
    struct __res_state state{};if(res_ninit(&state)!=0)return out;
    struct Close{struct __res_state* s;~Close(){res_nclose(s);}} close{&state};
    state.retrans=1;state.retry=1;
    std::array<unsigned char,4096> wire{};std::string host(name);
    int len=res_nquery(&state,host.c_str(),ns_c_in,ns_t_srv,wire.data(),wire.size());
    if(len<0||static_cast<std::size_t>(len)>wire.size())return out;
    ns_msg message;if(ns_initparse(wire.data(),len,&message)<0)return out;
    for(int i=0;i<ns_msg_count(message,ns_s_an)&&out.size()<32;++i){
        ns_rr rr;if(ns_parserr(&message,ns_s_an,i,&rr)<0||ns_rr_type(rr)!=ns_t_srv||ns_rr_rdlen(rr)<7)continue;
        auto data=ns_rr_rdata(rr);std::array<char,NS_MAXDNAME> target{};
        int used=dn_expand(wire.data(),wire.data()+len,data+6,target.data(),target.size());
        if(used<0||used+6!=ns_rr_rdlen(rr)||!ns_get16(data+4)||std::string_view(target.data())==".")continue;
        auto parsed=parse_native_address(target.data());if(!parsed||parsed->explicit_port)continue;
        out.push_back({parsed->host,static_cast<std::uint16_t>(ns_get16(data+4)),static_cast<std::uint16_t>(ns_get16(data)),static_cast<std::uint16_t>(ns_get16(data+2))});
    }
    std::stable_sort(out.begin(),out.end(),[](auto& a,auto& b){return a.priority<b.priority;});return out;
}
class NativeDnsResolver {
public:
    using Clock=std::chrono::steady_clock;
    using Admit=std::function<bool(const NativeEndpoint&)>;
    using Nickname=std::function<std::optional<std::string>(std::string_view)>;
    using TsDns=std::function<std::optional<NativeEndpoint>(const NativeEndpoint&,std::string_view,std::uint16_t)>;
private:
    struct Cached {std::optional<NativeEndpoint> value;Clock::time_point expiry;};
    std::map<std::pair<std::string,std::uint16_t>,Cached> cache_;
public:
    // Owner is a serialized worker context. Every returned endpoint is
    // admitted again, including cache hits and nickname/TSDNS redirects.
    std::optional<NativeEndpoint> resolve(std::string_view input,std::uint16_t port,const Admit& admit,
        const Nickname& nickname={},const TsDns& tsdns={}){
        if(!admit)return {};
        auto parsed=parse_native_address(input,port);if(!parsed)return {};
        auto key=std::pair{std::string(input),port};auto now=Clock::now();
        if(auto i=cache_.find(key);i!=cache_.end()&&i->second.expiry>now){
            if(!i->second.value||admit(*i->second.value))return i->second.value;
        }
        auto accept=[&](NativeEndpoint e)->std::optional<NativeEndpoint>{
            auto p=parse_native_address(e.ip,e.port);if(!p||!p->numeric||p->explicit_port||!admit(e))return {};return e;};
        auto address=[&](std::string_view host,std::uint16_t p)->std::optional<NativeEndpoint>{
            for(auto& e:native_dns_addresses(host,p))if(auto v=accept(e))return v;return {};};
        if(!parsed->numeric&&!parsed->explicit_port&&parsed->host!="localhost"&&parsed->host.find('.')==std::string::npos&&nickname){
            if(auto n=nickname(parsed->host)){auto p=parse_native_address(*n,port);if(p)parsed=std::move(p);}
        }
        std::optional<NativeEndpoint> result;
        if(parsed->numeric)result=accept({parsed->host,parsed->port});
        else{
            for(auto& srv:native_dns_srv("_ts3._udp."+parsed->host)){
                result=address(srv.host,parsed->explicit_port?parsed->port:srv.port);if(result)break;
            }
            if(!result&&tsdns){
                std::vector<std::string> domains;auto h=parsed->host;std::vector<std::size_t> dots;
                for(std::size_t i=0;i<h.size();++i)if(h[i]=='.'&&i+1<h.size())dots.push_back(i);
                for(std::size_t i=1;i<=std::min<std::size_t>(3,dots.size());++i){
                    auto start=dots.size()>i?dots[dots.size()-i-1]+1:0;domains.push_back(h.substr(start));
                }
                for(auto& domain:domains){
                    for(auto& srv:native_dns_srv("_tsdns._tcp."+domain)){
                        if(auto endpoint=address(srv.host,srv.port))if(auto redirected=tsdns(*endpoint,parsed->host,port)){
                            if(parsed->explicit_port)redirected->port=parsed->port;result=accept(*redirected);if(result)break;
                        }
                    }if(result)break;
                }
                for(auto& domain:domains){
                    if(result)break;
                    if(auto endpoint=address(domain,41144))if(auto redirected=tsdns(*endpoint,parsed->host,port)){
                        if(parsed->explicit_port)redirected->port=parsed->port;result=accept(*redirected);
                    }
                }
            }
            if(!result)result=address(parsed->host,parsed->port);
        }
        if(cache_.size()>=256&&!cache_.contains(key))cache_.erase(cache_.begin());
        cache_.insert_or_assign(std::move(key),Cached{result,Clock::now()+std::chrono::minutes(result?10:1)});
        return result;
    }
};
}
