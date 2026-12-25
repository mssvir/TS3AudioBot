#include "mssv/ts_udp_socket.h"
#include <array>
#include <chrono>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v, const char* message) { if (!v) throw std::runtime_error(message); }
struct Fd { int fd; ~Fd() { if (fd >= 0) (void)close(fd); } };
void ready(int fd)
{
    pollfd p{fd,POLLIN,0};
    expect(poll(&p,1,1000)==1 && (p.revents&POLLIN), "loopback readable");
}
void loopback()
{
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    Fd other{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,IPPROTO_UDP)};
    expect(peer.fd>=0 && other.fd>=0,"socket fixture");
    sockaddr_in address{}; address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"bind loopback");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"bound port");
    UdpSocket client;
    expect(client.open(nullptr,0)==EINVAL,"invalid peer");
    expect(client.open(reinterpret_cast<sockaddr*>(&address),len)==0,"connect loopback");
    expect((fcntl(client.fd(),F_GETFL)&O_NONBLOCK)!=0 && (fcntl(client.fd(),F_GETFD)&FD_CLOEXEC)!=0,
        "nonblocking and cloexec");
    std::array<std::uint8_t,16> buffer{};
    expect(client.receive(buffer).state==UdpSocket::State::would_block,"empty receive");
    const std::array<std::uint8_t,3> data{7,8,9};
    expect(client.send(data).state==UdpSocket::State::ok,"whole send");
    ready(peer.fd);
    sockaddr_in source{}; socklen_t slen=sizeof(source);
    expect(recvfrom(peer.fd,buffer.data(),buffer.size(),0,reinterpret_cast<sockaddr*>(&source),&slen)==3 &&
        buffer[0]==7 && buffer[2]==9,"peer observed exact datagram");
    expect(sendto(other.fd,data.data(),data.size(),0,reinterpret_cast<sockaddr*>(&source),slen)==3,
        "unselected endpoint sent");
    expect(sendto(peer.fd,data.data(),data.size(),0,reinterpret_cast<sockaddr*>(&source),slen)==3,
        "selected peer response");
    ready(client.fd());
    auto result=client.receive(buffer);
    expect(result.state==UdpSocket::State::ok && result.size==3 && buffer[0]==7,"peer received");
    expect(client.receive(buffer).state==UdpSocket::State::would_block,"other endpoint filtered");
    std::array<std::uint8_t,32> large{};
    expect(sendto(peer.fd,large.data(),large.size(),0,reinterpret_cast<sockaddr*>(&source),slen)==32,"oversize");
    ready(client.fd());
    expect(client.receive(buffer).state==UdpSocket::State::truncated,"truncated rejected");
    expect(client.send({}).state==UdpSocket::State::invalid,"empty send rejected");
    client.close();
    expect(client.fd()==-1 && client.receive(buffer).state==UdpSocket::State::invalid,"closed");
}
}
int main()
{
    try { loopback(); std::cout << "mssv UDP loopback tests: ok\n"; return 0; }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
