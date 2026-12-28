// Licensed under the Open Software License v. 3.0.
// Actual local connected socket, synthetic credentials and bot snapshot.
// No real service, network listener, production credentials or writes.
#include "mssv/native_http_read_connection.h"
#include "mssv/token_expiry.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
using namespace mssv::ts;
namespace {
using Conn=NativeHttpReadConnection<4096>;
struct Context {std::int64_t now=100;std::int64_t expiry=100;bool allowed=true;};
std::optional<std::string_view> lookup(void* raw,std::string_view uid)noexcept{
    const auto& c=*static_cast<Context*>(raw);
    if(uid!="test"||!mssv::TokenExpiry::active(c.now,c.expiry))return {};
    return "token";
}
bool right(void* raw,const ApiPrincipal& p,std::string_view,const ApiReadScope& scope)noexcept{
    return static_cast<Context*>(raw)->allowed&&p.status==ApiAuthStatus::authenticated&&p.user()=="test"&&
        (scope.kind!=ApiReadScope::Kind::active||(scope.registration&&scope.registration->generation==7));
}
std::string request(std::string_view header,Context& ctx){
    int fd[2];assert(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,fd)==0);
    Conn conn;const auto now=std::chrono::steady_clock::now();
    assert(!conn.adopt(fd[0],now,now+std::chrono::seconds(2),false));
    assert(conn.adopt(fd[0],now,now+std::chrono::seconds(2),true));
    const std::array<ActiveBotView,1> bots{{{{0,7},{},std::string_view("music"),{},PanelBotStatus::connected}}};
    assert(send(fd[1],header.data(),header.size(),MSG_NOSIGNAL)==static_cast<ssize_t>(header.size()));
    conn.step(now,POLLIN,false,lookup,&ctx,right,&ctx,bots,{});
    assert(conn.phase()==Conn::Phase::writing);
    conn.step(now,POLLOUT,false,lookup,&ctx,right,&ctx,bots,{});
    assert(conn.phase()==Conn::Phase::closed);
    std::string result;std::array<char,8192> data{};
    for(;;){auto n=recv(fd[1],data.data(),data.size(),0);assert(n>=0);if(!n)break;result.append(data.data(),static_cast<std::size_t>(n));}
    close(fd[1]);return result;
}
}
int main(){
    constexpr auto auth="GET /api/bot/list HTTP/1.1\r\nHost: fixture\r\nAuthorization: Basic dGVzdDp0b2tlbg==\r\n\r\n";
    Context ctx;
    auto ok=request(auth,ctx);
    assert(ok.starts_with("HTTP/1.1 200 OK\r\n"));
    assert(ok.ends_with(R"([{"Id":0,"Name":"music","Server":null,"Status":2}])"));
    ctx.now=101;assert(request(auth,ctx).starts_with("HTTP/1.1 401 "));
    ctx.now=100;ctx.allowed=false;assert(request(auth,ctx).starts_with("HTTP/1.1 403 "));
    ctx.allowed=true;
    assert(request("GET /api/bot/list HTTP/1.1\r\nHost: fixture\r\nAuthorization: Basic dGVzdDp0b2tlbg==\r\nAuthorization: Basic dGVzdDp0b2tlbg==\r\n\r\n",ctx).starts_with("HTTP/1.1 400 "));
    assert(request("GET /api/bot/list HTTP/1.1\r\nHost: fixture\r\nTransfer-Encoding: chunked\r\n\r\n",ctx).starts_with("HTTP/1.1 400 "));
    assert(request("GET /api/bot/list HTTP/1.1\r\nHost: fixture\r\n\r\n",ctx).starts_with("HTTP/1.1 401 "));
    std::cout<<"NATIVE_READ_API_SOCKET_PASS\n";
}
