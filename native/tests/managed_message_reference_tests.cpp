// Licensed under OSL-3.0. Native schema/decoder translation of managed message fixtures.
#include "mssv/ts_message_decoder.h"
#include <cassert>
using namespace mssv::ts;
namespace {
using namespace messages;
std::vector<Message> decode_fixture(std::string_view schema,std::string_view wire,CommandTextKind kind=CommandTextKind::named){
    auto s=find_schema(schema);assert(s);
    auto rows=decode(wire,kind,*s);assert(rows);return std::move(*rows);
}
template<class T>const T& field(const Message& row,const char* name){return std::get<T>(row.members.at(name));}
void cases(){
    auto a=decode_fixture("ChannelChanged","notifychannelchanged cid=6");
    assert(a.size()==1&&field<std::uint64_t>(a[0],"ChannelId")==6);
    auto b=decode_fixture("ClientChatComposing",R"(notifyclientchatcomposing clid=42 cluid=asdfe\/rvt==)");
    assert(b.size()==1&&field<std::uint64_t>(b[0],"ClientId")==42&&field<std::string>(b[0],"ClientUid")=="asdfe/rvt==");
    auto c=decode_fixture("ChannelChanged","notifychannelchanged cid=5 | cid=4");
    assert(c.size()==2&&field<std::uint64_t>(c[0],"ChannelId")==5&&field<std::uint64_t>(c[1],"ChannelId")==4);
    auto d=decode_fixture("ClientChatComposing",R"(notifyclientchatcomposing cluid=asdfe\/rvt== clid=42 | clid=1337)");
    assert(d.size()==2&&field<std::uint64_t>(d[0],"ClientId")==42&&field<std::uint64_t>(d[1],"ClientId")==1337);
    for(const auto& row:d)assert(field<std::string>(row,"ClientUid")=="asdfe/rvt==");
    auto e=decode_fixture("ClientList",R"(clid=1 cid=1 client_database_id=2 client_nickname=TestBob1 client_type=0 client_unique_identifier=u\/dFMOFFipxS9fJ8HKv0KH6WVzA=|clid=2 cid=4 client_database_id=2 client_nickname=TestBob client_type=0 client_unique_identifier=u\/dFMOFFipxS9fJ8HKv0KH6WVzA=|clid=3 cid=4 client_database_id=6 client_nickname=Splamy client_type=0 client_unique_identifier=uA0U7t4PBxdJ5TLnarsOHQh4\/tY=|clid=4 cid=4 client_database_id=7 client_nickname=AudioBud client_type=0 client_unique_identifier=b+P0CqXms5I0C+A66HZ4Sbu\/PNw=)",CommandTextKind::response);
    assert(e.size()==4);
    const std::array<std::uint64_t,4> channels{1,4,4,4},db{2,2,6,7};
    const std::array<std::string_view,4> names{"TestBob1","TestBob","Splamy","AudioBud"},
        uids{"u/dFMOFFipxS9fJ8HKv0KH6WVzA=","u/dFMOFFipxS9fJ8HKv0KH6WVzA=","uA0U7t4PBxdJ5TLnarsOHQh4/tY=","b+P0CqXms5I0C+A66HZ4Sbu/PNw="};
    for(std::size_t i=0;i<e.size();++i){
        assert(field<std::uint64_t>(e[i],"ClientId")==i+1&&field<std::uint64_t>(e[i],"ChannelId")==channels[i]);
        assert(field<std::uint64_t>(e[i],"DatabaseId")==db[i]&&field<std::string>(e[i],"Name")==names[i]);
        assert(field<std::int64_t>(e[i],"ClientType")==0&&field<std::string>(e[i],"Uid")==uids[i]);
    }
    auto raw=decode_raw_response("a=1 c=3 b=2|b=4|b=5");
    assert(raw&&raw->size()==3);
    for(std::size_t i=0;i<raw->size();++i)assert(raw->at(i).at("b")==std::to_string(i+2));
}
}
int main(){cases();}
