// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_session_send.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void exercise()
{
    SessionSender sender;CryptoMaterial receiver;
    const std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    const std::array<std::uint8_t,2> payload{1,2};
    const auto direction=Direction::client_to_server;
    expect(!sender.stage(Type::command,0,0,payload),"inactive");
    expect(!sender.initialize(Direction::server_to_client,SendStart::modern_client,alpha,beta,shared),
        "invalid starting counter");
    expect(sender.initialize(direction,SendStart::modern_client,alpha,beta,shared)&&
        receiver.initialize(alpha,beta,shared),"initialize");
    expect(!sender.initialize(direction,SendStart::zero,alpha,beta,shared),"active reinit rejected");
    expect(!sender.stage(Type::init1,0,0,payload)&&
        !sender.stage(Type::command,0x80,0,payload),"no plaintext path");
    std::array<std::uint8_t,488> oversized{};
    expect(!sender.stage(Type::command,0,0,oversized),"invalid size before sequence reservation");
    expect(sender.stage(Type::command,0x20,7,payload),"first session command");
    const auto p=sender.pending();
    expect(p&&p->sequence.id==2&&p->sequence.generation==0&&p->header.client_id==7,"modern ID");
    std::array<std::uint8_t,32> cached{};
    std::copy(p->wire.begin(),p->wire.end(),cached.begin());
    expect(!sender.stage(Type::command,0,7,payload)&&
        std::equal(p->wire.begin(),p->wire.end(),cached.begin()),"blocked transport retains exact wire");
    std::array<std::uint8_t,2> plain{};
    expect(open_encrypted_packet(receiver,direction,0,p->wire,plain)&&plain==payload,"decrypt");
    expect(sender.mark_sent()&&!sender.pending()&&!sender.mark_sent(),"commit once");
    expect(sender.stage(Type::ack,0,7,payload)&&sender.pending()->sequence.id==0&&sender.mark_sent(),
        "separate lane");
    expect(sender.stage(Type::command,0x20,7,payload)&&sender.pending()->sequence.id==3,
        "next command ID");
    sender.reset();shared[0]=1;
    expect(sender.initialize(direction,SendStart::legacy_client,alpha,beta,shared)&&
        sender.stage(Type::command,0,0,payload)&&sender.pending()->sequence.id==1,"legacy counter");
    sender.reset();expect(!sender.ready()&&!sender.pending(),"teardown");
}
}
int main(){try{exercise();std::cout<<"mssv session send tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
