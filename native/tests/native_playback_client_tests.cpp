// Licensed under the Open Software License v. 3.0.
#include "mssv/process_session.h"
#include "mssv/ts_handshake_fields.h"
#include "mssv/ts_init_state.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <opus.h>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
using namespace mssv::ts;
using namespace std::chrono_literals;
constexpr std::size_t short_packets=20;
constexpr std::size_t sustained_packets=1600;

void expect(bool condition,const char* message)
{
    if(!condition) throw std::runtime_error(message);
}

struct Fd {
    int value=-1;
    ~Fd(){if(value>=0) (void)close(value);}
};

void write_all(int fd,const void* source,std::size_t size)
{
    const auto* cursor=static_cast<const std::uint8_t*>(source);
    while(size){
        const auto count=write(fd,cursor,size);
        if(count<0&&errno==EINTR) continue;
        expect(count>0,"write fixture input");
        cursor+=count;
        size-=static_cast<std::size_t>(count);
    }
}

struct TrackFile {
    char name[32]="/tmp/mssv-native-track-XXXXXX";
    bool created=false;
    ~TrackFile(){if(created) (void)unlink(name);}
};

void make_track(TrackFile& track,std::size_t packets)
{
    const auto samples=packets*960*2;
    constexpr std::size_t header=44;
    std::vector<std::uint8_t> wav(header+samples*2);
    const auto put32=[&](std::size_t at,std::uint32_t value){
        for(unsigned i=0;i<4;++i) wav[at+i]=static_cast<std::uint8_t>(value>>(i*8));
    };
    std::copy_n("RIFF",4,wav.begin());
    put32(4,wav.size()-8);
    std::copy_n("WAVEfmt ",8,wav.begin()+8);
    put32(16,16);
    wav[20]=1;
    wav[22]=2;
    put32(24,48000);
    put32(28,48000*4);
    wav[32]=4;
    wav[34]=16;
    std::copy_n("data",4,wav.begin()+36);
    put32(40,samples*2);
    for(std::size_t i=0;i<samples;++i){
        const auto sample=static_cast<std::uint16_t>((i/80)%2?1800:-1800);
        wav[header+i*2]=static_cast<std::uint8_t>(sample);
        wav[header+i*2+1]=static_cast<std::uint8_t>(sample>>8);
    }
    const Fd fd{mkostemp(track.name,O_CLOEXEC)};
    expect(fd.value>=0,"create synthetic WAV file");
    track.created=true;
    write_all(fd.value,wav.data(),wav.size());
}

struct LoopbackPeer {
    Fd fd{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    sockaddr_in local{},client{};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,normal_outgoing_limit> wire{};

    LoopbackPeer()
    {
        expect(fd.value>=0,"create synthetic UDP peer");
        local.sin_family=AF_INET;
        local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        expect(bind(fd.value,reinterpret_cast<const sockaddr*>(&local),sizeof(local))==0,"bind synthetic UDP peer");
        socklen_t len=sizeof(local);
        expect(getsockname(fd.value,reinterpret_cast<sockaddr*>(&local),&len)==0,"get synthetic UDP port");
    }

    std::span<const std::uint8_t> receive()
    {
        pollfd ready{fd.value,POLLIN,0};
        expect(poll(&ready,1,2500)==1&&(ready.revents&POLLIN),"native client datagram deadline");
        sockaddr_in remote{};
        socklen_t len=sizeof(remote);
        const auto count=recvfrom(fd.value,raw.data(),raw.size(),0,reinterpret_cast<sockaddr*>(&remote),&len);
        expect(count>0&&len==sizeof(remote)&&remote.sin_addr.s_addr==htonl(INADDR_LOOPBACK),"loopback datagram source");
        expect(client.sin_port==0||remote.sin_port==client.sin_port,"single client UDP endpoint");
        client=remote;
        return std::span{raw}.first(static_cast<std::size_t>(count));
    }

    void send(std::optional<std::size_t> size)
    {
        expect(size&&sendto(fd.value,wire.data(),*size,0,reinterpret_cast<const sockaddr*>(&client),
            sizeof(client))==static_cast<ssize_t>(*size),"send synthetic peer datagram");
    }

    DatagramView init_step(std::uint8_t step)
    {
        const auto packet=open_init1_packet(Direction::client_to_server,receive());
        expect(packet&&packet->payload.size()>=5&&packet->payload[4]==step,"native client Init1 step");
        return *packet;
    }

    void init_reply(std::span<const std::uint8_t> payload)
    {
        send(seal_init1_packet(Direction::server_to_client,
            Header{101,0,Type::init1,static_cast<std::uint8_t>(Flag::unencrypted)},payload,wire));
    }

    std::pair<InitAlpha,InitAlpha> offer_key(Identity& server,bool modern=false)
    {
        (void)init_step(0);
        std::array<std::uint8_t,21> echo{};
        echo[0]=1;
        echo.back()=7;
        init_reply(echo);
        (void)init_step(2);
        std::array<std::uint8_t,init_challenge_size> challenge{};
        challenge[0]=3;
        challenge[64]=3;
        challenge[128]=17;
        challenge[132]=3;
        init_reply(challenge);
        const auto reply=init_step(4);
        expect(reply.payload.size()>init_reply_prefix_size,"native client identity reply");
        const auto command=reply.payload.subspan(init_reply_prefix_size);
        ParsedCommandText parsed{};
        InitAlpha alpha{},beta{};
        beta.fill(7);
        expect(handshake_detail::parse({reinterpret_cast<const char*>(command.data()),command.size()},
            "clientinitiv",4,parsed)&&handshake_detail::decode(handshake_detail::field(parsed,"alpha"),alpha)==alpha.size(),
            "native client alpha in identity reply");

        std::array<char,108> omega{};
        std::array<unsigned char,17> a64{},b64{};
        const auto omega_size=server.public_base64(omega);
        expect(omega_size&&EVP_EncodeBlock(a64.data(),alpha.data(),alpha.size())==16&&
            EVP_EncodeBlock(b64.data(),beta.data(),beta.size())==16,"encode synthetic negotiation");
        std::string fields;
        if(modern){
            // The local observer stops before any license or proof validation.
            const std::string beta54(72,'A');
            fields="initivexpand2 beta="+beta54+" omega="+std::string(omega.data(),*omega_size)+
                " l=AA== proof=AA== ot=1 tvd=";
        }else{
            fields=std::string("initivexpand alpha=")+reinterpret_cast<const char*>(a64.data())+
                " beta="+reinterpret_cast<const char*>(b64.data())+" omega="+std::string(omega.data(),*omega_size);
        }
        send(seal_bootstrap_packet(Direction::server_to_client,Header{0,0,Type::command,0},
            {reinterpret_cast<const std::uint8_t*>(fields.data()),fields.size()},wire));
        return {alpha,beta};
    }

    void negotiate(Identity& server,const PublicPoint& client_point,CryptoMaterial& material)
    {
        const auto [alpha,beta]=offer_key(server);
        const auto ack=open_bootstrap_packet(Direction::client_to_server,receive(),scratch);
        expect(ack&&ack->header.type==Type::ack&&ack->header.packet_id==0&&ack->size==2&&
            read_be16(scratch.data())==0,"native client negotiation ACK");
        SharedSecret secret{};
        expect(server.legacy_shared_secret(client_point,secret)&&material.initialize(alpha,beta,secret),
            "derive synthetic peer session keys");
    }
};

std::string hex_point(const PublicPoint& point)
{
    constexpr std::string_view digits="0123456789abcdef";
    std::string hex;
    hex.reserve(point.size()*2);
    for(const auto byte:point){
        hex+=digits[byte>>4];
        hex+=digits[byte&15];
    }
    return hex;
}

void verify_key_observation(const char* observer,bool modern)
{
    LoopbackPeer peer;
    Identity server;
    PublicPoint pin{};
    std::array<std::uint8_t,32> scalar{};
    scalar.back()=2;
    expect(server.import_scalar(scalar)&&server.public_point(pin),"synthetic server key for observer");
    const auto port=std::to_string(ntohs(peer.local.sin_port));
    const char* args[]={port.c_str()};
    mssv_process_session* raw=nullptr;
    expect(mssv_session_open(observer,args,std::size(args),&raw,nullptr,nullptr)==MSSV_SESSION_STARTED,
        "spawn local server key observer");
    const std::unique_ptr<mssv_process_session,decltype(&mssv_session_destroy)> process(raw,mssv_session_destroy);
    const Fd output{mssv_session_take_stdout(raw)};
    expect(output.value>=0,"take local key observer stdout");
    (void)peer.offer_key(server,modern);
    pollfd ready{output.value,POLLIN,0};
    expect(poll(&ready,1,2500)==1&&(ready.revents&POLLIN),"observer prints the public point");
    std::array<char,256> result{};
    const auto size=read(output.value,result.data(),result.size());
    expect(size>0&&std::string_view(result.data(),static_cast<std::size_t>(size))==hex_point(pin)+"\n",
        "observer exports only the expected public point");
    const auto deadline=std::chrono::steady_clock::now()+2s;
    int status=0;
    while((status=mssv_session_poll_exit(raw))==0&&std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(10ms);
    int kind=0,code=0;
    expect(status==1&&mssv_session_exit_result(raw,&kind,&code)==1&&kind==MSSV_SESSION_EXIT_CODE&&code==0,
        "public key observer exits before session activation");
    pollfd socket{peer.fd.value,POLLIN,0};
    expect(poll(&socket,1,0)==0,"observer never acknowledges negotiation or starts a session");
    expect(mssv_session_stop(raw,100,1000)==0&&mssv_session_active_count()==0,"observer fixture cleanup");
}

using PlaybackProcess=std::unique_ptr<mssv_process_session,decltype(&mssv_session_destroy)>;
constexpr std::string_view clientinit="clientinit client_nickname=loopback";

PlaybackProcess launch_playback(const char* client_exe,const char* ffmpeg,LoopbackPeer& peer,
    const TrackFile& track,const Identity& identity,const PublicPoint& pin,const char* trust_dir,
    bool guard=false)
{
    peer.client={};
    const auto port=std::to_string(ntohs(peer.local.sin_port));
    expect(!guard||!trust_dir,"guard fixture uses explicit pin");
    const char* args[]={"127.0.0.1",port.c_str(),"legacy",ffmpeg,track.name,
        guard?"--verify-channel-id":"--trust-dir",guard?"42":trust_dir};
    mssv_process_session* raw=nullptr;
    expect(mssv_session_open(client_exe,args,(guard||trust_dir)?std::size(args):std::size(args)-2,
        &raw,nullptr,nullptr)==MSSV_SESSION_STARTED,
        "spawn native client executable");
    PlaybackProcess process(raw,mssv_session_destroy);
    const Fd input{mssv_session_take_stdin(raw)};
    expect(input.value>=0,"take native client stdin");
    std::array<char,152> secret{};
    const auto size=identity.combined_base64(secret);
    expect(size.has_value(),"encode synthetic client identity");
    std::string config(secret.data(),*size);
    config+='\n';
    config+=trust_dir?"-":hex_point(pin);
    config+='\n';
    config+=clientinit;
    config+='\n';
    write_all(input.value,config.data(),config.size());
    return process;
}

void verify_playback(const char* client_exe,const char* ffmpeg,LoopbackPeer& peer,bool sustained,
    const char* trust_dir=nullptr,std::uint8_t server_scalar=2)
{
    TrackFile track;
    const auto audio_packets=sustained?sustained_packets:short_packets;
    make_track(track,audio_packets);
    Identity identity,server;
    PublicPoint pin{},client_point{};
    std::array<std::uint8_t,32> scalar{};
    scalar.back()=1;
    expect(identity.import_scalar(scalar)&&identity.public_point(client_point),"synthetic client identity");
    scalar.back()=server_scalar;
    expect(server.import_scalar(scalar)&&server.public_point(pin),"synthetic server pin");

    const auto process=launch_playback(client_exe,ffmpeg,peer,track,identity,pin,trust_dir);
    auto* raw=process.get();
    const Fd output{mssv_session_take_stdout(raw)};
    expect(output.value>=0,"take native client stdout");

    CryptoMaterial material;
    peer.negotiate(server,client_point,material);
    const auto init=open_encrypted_packet(material,Direction::client_to_server,0,peer.receive(),peer.scratch);
    expect(init&&init->header.type==Type::command&&init->header.packet_id==1&&
        std::string_view(reinterpret_cast<const char*>(peer.scratch.data()),init->size)==clientinit,"native clientinit command");
    const auto ack=encode_ack(1);
    peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{0,0,Type::ack,0},
        Sequence{0,0},ack,peer.wire));
    const std::string_view confirm="initserver aclid=7";
    peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{1,0,Type::command,0},
        Sequence{1,0},{reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()},peer.wire));
    const auto confirmed_at=std::chrono::steady_clock::now();
    const auto confirmed_ack=open_encrypted_packet(material,Direction::client_to_server,0,peer.receive(),peer.scratch);
    expect(confirmed_ack&&confirmed_ack->header.type==Type::ack&&confirmed_ack->size==2&&
        read_be16(peer.scratch.data())==1,"native client confirmation ACK before audio");

    int error=OPUS_OK;
    const std::unique_ptr<OpusDecoder,decltype(&opus_decoder_destroy)> decoder(
        opus_decoder_create(48000,2,&error),opus_decoder_destroy);
    expect(decoder&&error==OPUS_OK,"independent Opus decoder");
    std::array<opus_int16,1920> pcm{};
    bool audible=false;
    std::uint16_t probes=0,probe_acks=0;
    for(std::size_t i=0;i<audio_packets;){
        const auto wire=peer.receive();
        const auto view=parse_datagram(Direction::client_to_server,wire);
        expect(view.has_value(),"native client datagram header");
        if(sustained&&view->header.type==Type::command){
            const auto request=open_encrypted_packet(material,Direction::client_to_server,0,wire,peer.scratch);
            const auto request_id=static_cast<std::uint16_t>(probes+2);
            expect(request&&request->header.packet_id==request_id&&request->header.client_id==7,
                "authenticated session probe sequence");
            ParsedCommandText command{};
            const std::string_view text(reinterpret_cast<const char*>(peer.scratch.data()),request->size);
            expect(handshake_detail::parse(text,"clientinfo",2,command)&&
                handshake_detail::field(command,"clid")=="7", "read-only probe targets the confirmed local client");
            const auto return_code=handshake_detail::field(command,"return_code");
            expect(return_code==std::to_string(probes+1),"tracked probe response code");
            const auto ack_id=static_cast<std::uint16_t>(probes+1);
            const auto reply=encode_ack(request_id);
            peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{ack_id,0,Type::ack,0},
                Sequence{ack_id,0},reply,peer.wire));
            // A correlated error also completes the request. The fresh
            // encrypted ACK and reply prove peer liveness either way.
            const auto status=std::string(probes==0?"error id=2568 msg=denied return_code=":
                "error id=0 msg=ok return_code=")+std::string(return_code);
            peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{request_id,0,Type::command,0},
                Sequence{request_id,0},{reinterpret_cast<const std::uint8_t*>(status.data()),status.size()},peer.wire));
            ++probes;
            continue;
        }
        if(sustained&&view->header.type==Type::ack){
            const auto response_ack=open_encrypted_packet(material,Direction::client_to_server,0,wire,peer.scratch);
            expect(response_ack&&response_ack->size==2&&probe_acks<probes&&
                read_be16(peer.scratch.data())==probe_acks+2,"client acknowledges the probe reply");
            ++probe_acks;
            continue;
        }
        const auto packet=open_plain_packet(material,Direction::client_to_server,wire);
        expect(packet&&packet->header.type==Type::voice&&packet->header.packet_id==i&&
            packet->header.client_id==7&&packet->payload.size()>3&&read_be16(packet->payload.data())==i&&
            packet->payload[2]==5,"native client channel voice wire");
        const auto data=packet->payload.subspan(3);
        expect(opus_decode(decoder.get(),data.data(),static_cast<opus_int32>(data.size()),pcm.data(),960,0)==960,
            "native client wire decodes to 20 ms stereo");
        audible=audible||std::any_of(pcm.begin(),pcm.end(),[](auto value){return value>100||value< -100;});
        ++i;
    }
    expect(audible,"received non-silent audio from the native executable");
    if(sustained) expect(probes>=2&&probe_acks>=2&&std::chrono::steady_clock::now()-confirmed_at>30s,
        "authenticated probes preserve playback beyond the idle timeout");

    const auto deadline=std::chrono::steady_clock::now()+3s;
    int status=0;
    while((status=mssv_session_poll_exit(raw))==0&&std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(10ms);
    int exit_kind=0,exit_code=0;
    expect(status==1&&mssv_session_exit_result(raw,&exit_kind,&exit_code)==1&&
        exit_kind==MSSV_SESSION_EXIT_CODE&&exit_code==0,"native client natural exit");
    std::array<char,128> result{};
    const auto size=read(output.value,result.data(),result.size());
    expect(size>0&&std::string_view(result.data(),static_cast<std::size_t>(size))==
        ("session_confirmed\naudio_staged="+std::to_string(audio_packets)+
         " udp_voice_sent="+std::to_string(audio_packets)+"\nplayback_complete\n"),
        "native client reports exact staged and kernel-accepted voice counts at completion");
    expect(mssv_session_stop(raw,100,1000)==0&&mssv_session_active_count()==0,"native client fixture cleanup");
}


enum class GuardCase { correct,wrong_channel,wrong_uid,move_before_snapshot,move,leave,deleted };

void verify_guarded_playback(const char* client_exe,const char* ffmpeg,GuardCase test)
{
    LoopbackPeer peer;
    TrackFile track;
    make_track(track,short_packets);
    Identity identity,server;
    PublicPoint pin{},client_point{};
    ClientUid uid{};
    std::array<std::uint8_t,32> scalar{};
    scalar.back()=1;
    expect(identity.import_scalar(scalar)&&identity.public_point(client_point)&&identity.uid(uid),
        "guarded synthetic identity");
    scalar.back()=2;
    expect(server.import_scalar(scalar)&&server.public_point(pin),"guarded synthetic pin");
    const auto process=launch_playback(client_exe,ffmpeg,peer,track,identity,pin,nullptr,true);
    auto* raw=process.get();
    const Fd output{mssv_session_take_stdout(raw)};
    expect(output.value>=0,"guarded client stdout");
    CryptoMaterial material;
    peer.negotiate(server,client_point,material);
    const auto init=open_encrypted_packet(material,Direction::client_to_server,0,peer.receive(),peer.scratch);
    expect(init&&init->header.type==Type::command&&init->header.packet_id==1,"guarded clientinit");
    const auto send_ack=[&](std::uint16_t id,std::uint16_t target){
        const auto ack=encode_ack(target);
        peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{id,0,Type::ack,0},
            Sequence{id,0},ack,peer.wire));
    };
    const auto send_command=[&](std::uint16_t id,std::string_view text){
        peer.send(seal_encrypted_packet(material,Direction::server_to_client,Header{id,0,Type::command,0},
            Sequence{id,0},{reinterpret_cast<const std::uint8_t*>(text.data()),text.size()},peer.wire));
    };
    const auto receive_ack=[&](std::uint16_t target){
        const auto ack=open_encrypted_packet(material,Direction::client_to_server,0,peer.receive(),peer.scratch);
        expect(ack&&ack->header.type==Type::ack&&ack->size==2&&
            read_be16(peer.scratch.data())==target,"guarded command ACK (no premature voice)");
    };
    const auto quiet=[&]{
        pollfd fd{peer.fd.value,POLLIN,0};
        expect(poll(&fd,1,100)==0,"no voice or new datagram before snapshot completion");
    };
    send_ack(0,1);
    send_command(1,"initserver aclid=7");
    receive_ack(1);
    const auto request=open_encrypted_packet(material,Direction::client_to_server,0,peer.receive(),peer.scratch);
    expect(request&&request->header.type==Type::command&&request->header.packet_id==2&&
        request->header.client_id==7,"guarded self snapshot request precedes audio");
    ParsedCommandText parsed{};
    const std::string_view request_text(reinterpret_cast<const char*>(peer.scratch.data()),request->size);
    expect(handshake_detail::parse(request_text,"clientinfo",2,parsed)&&
        handshake_detail::field(parsed,"clid")=="7"&&handshake_detail::field(parsed,"return_code")=="1",
        "guarded self snapshot target and correlation");
    send_ack(1,2);
    quiet();
    if(test==GuardCase::move_before_snapshot){
        send_command(2,"notifyclientmoved clid=7 ctid=43");
    }else{
        if(test==GuardCase::wrong_uid)uid[0]=uid[0]=='A'?'B':'A';
        std::array<char,256> body{};
        const std::array<CommandField,3> fields{{{"clid","7"},{"cid",test==GuardCase::wrong_channel?"43":"42"},
            {"client_unique_identifier",std::string_view(uid.data(),uid.size())}}};
        const bool teaspeak=test==GuardCase::correct;
        const auto size=build_command_text(teaspeak?"notifyclientinfo":"body",fields,body);
        expect(size&&*size>5,"serialize guarded snapshot body");
        const std::string_view row(body.data(),*size);
        if(teaspeak){
            const std::string notification=std::string(row)+" client_away_message";
            send_command(2,notification);
        }else{
            send_command(2,row.substr(5));
        }
        receive_ack(2);
        quiet();
        send_command(3,"error id=0 msg=ok return_code=1");
    }
    const bool authorized=test==GuardCase::correct||test==GuardCase::move||
        test==GuardCase::leave||test==GuardCase::deleted;
    if(authorized){
        receive_ack(3);
        int error=OPUS_OK;
        const std::unique_ptr<OpusDecoder,decltype(&opus_decoder_destroy)> decoder(
            opus_decoder_create(48000,2,&error),opus_decoder_destroy);
        expect(decoder&&error==OPUS_OK,"guarded independent decoder");
        std::array<opus_int16,1920> pcm{};
        bool audible=false;
        for(std::size_t i=0;i<(test==GuardCase::correct?short_packets:3);++i){
            const auto packet=open_plain_packet(material,Direction::client_to_server,peer.receive());
            expect(packet&&packet->header.type==Type::voice&&packet->header.packet_id==i&&
                packet->payload.size()>3&&packet->payload[2]==5,"guarded voice after verified snapshot");
            const auto data=packet->payload.subspan(3);
            expect(opus_decode(decoder.get(),data.data(),static_cast<opus_int32>(data.size()),pcm.data(),960,0)==960,
                "guarded voice decodes independently");
            audible=audible||std::any_of(pcm.begin(),pcm.end(),[](auto v){return v>100||v< -100;});
        }
        expect(audible,"guarded audio is non-silent");
        if(test!=GuardCase::correct){
            send_command(4,test==GuardCase::move?"notifyclientmoved clid=7 ctid=43":
                test==GuardCase::leave?"notifyclientleftview clid=7":"notifychanneldeleted cid=42");
        }
    }
    // A revocation can race with previously sent UDP. Do not claim that
    // packets already in flight can be recalled. Require an early failed
    // exit, and for rejected snapshots require zero received voice.
    const auto deadline=std::chrono::steady_clock::now()+3s;
    std::size_t trailing_voice=0;
    int status=0;
    while((status=mssv_session_poll_exit(raw))==0&&std::chrono::steady_clock::now()<deadline){
        pollfd ready{peer.fd.value,POLLIN,0};
        if(poll(&ready,1,5)==1){
            const auto packet=parse_datagram(Direction::client_to_server,peer.receive());
            expect(packet.has_value(),"guarded trailing datagram");
            if(packet->header.type==Type::voice)++trailing_voice;
        }
    }
    for(;;){
        pollfd ready{peer.fd.value,POLLIN,0};
        if(poll(&ready,1,0)!=1)break;
        const auto packet=parse_datagram(Direction::client_to_server,peer.receive());
        expect(packet.has_value(),"guarded queued datagram");
        if(packet->header.type==Type::voice)++trailing_voice;
    }
    const bool success=test==GuardCase::correct;
    int kind=0,code=0;
    expect(status==1&&mssv_session_exit_result(raw,&kind,&code)==1&&
        kind==MSSV_SESSION_EXIT_CODE&&code==(success?0:1),"guarded client exit status");
    if(!authorized)expect(trailing_voice==0,"rejected snapshot or pre-snapshot move sends zero voice");
    else if(!success)expect(trailing_voice<short_packets-3,"revocation interrupts remaining playback");
    else expect(trailing_voice==0,"no extra voice on successful completion");
    std::array<char,256> result{};
    const auto size=read(output.value,result.data(),result.size());
    expect(size>0,"guarded result receipt");
    const std::string_view receipt(result.data(),static_cast<std::size_t>(size));
    const auto expected=success?"session_confirmed\nchannel_snapshot_verified\naudio_staged="+
        std::to_string(short_packets)+" udp_voice_sent="+std::to_string(short_packets)+"\nplayback_complete\n":
        authorized?std::string("session_confirmed\nchannel_snapshot_verified\n"):std::string("session_confirmed\n");
    expect(receipt==expected,
        "guarded receipt never claims unauthorized completion");
    expect(mssv_session_stop(raw,100,1000)==0&&mssv_session_active_count()==0,"guarded fixture cleanup");
}

void verify_endpoint_trust(const char* client_exe,const char* ffmpeg)
{
    struct Directory {
        char path[40]="/tmp/mssv-native-trust-XXXXXX";
        bool created=false;
        ~Directory(){std::error_code error;if(created)std::filesystem::remove_all(path,error);}
    } trust;
    trust.created=mkdtemp(trust.path)!=nullptr;
    expect(trust.created,"private endpoint trust directory");
    LoopbackPeer first,second,unconfirmed;
    const auto key_path=[&](const LoopbackPeer& peer){
        return std::filesystem::path(trust.path)/
            ("127.0.0.1_"+std::to_string(ntohs(peer.local.sin_port))+".pin");
    };
    const auto read_key=[&](const LoopbackPeer& peer){
        std::ifstream file(key_path(peer));
        std::string key;
        expect(static_cast<bool>(std::getline(file,key)),"read confirmed endpoint key");
        return key;
    };
    verify_playback(client_exe,ffmpeg,first,false,trust.path,2);
    verify_playback(client_exe,ffmpeg,second,false,trust.path,3);
    const auto first_key=read_key(first);

    Identity identity,replacement;
    PublicPoint replacement_point{};
    std::array<std::uint8_t,32> scalar{};
    scalar.back()=1;
    expect(identity.import_scalar(scalar),"synthetic client identity");
    scalar.back()=3;
    expect(replacement.import_scalar(scalar)&&replacement.public_point(replacement_point),"replacement server key");
    expect(first_key!=hex_point(replacement_point)&&read_key(second)==hex_point(replacement_point),
        "different endpoints retain different keys");
    verify_playback(client_exe,ffmpeg,first,false,trust.path,2);

    TrackFile track;
    make_track(track,short_packets);
    {
        const auto process=launch_playback(client_exe,ffmpeg,unconfirmed,track,identity,replacement_point,trust.path);
        (void)unconfirmed.offer_key(replacement);
        expect(mssv_session_stop(process.get(),100,1000)==0,"stop unconfirmed client");
        expect(!std::filesystem::exists(key_path(unconfirmed)),"an unconfirmed key is never persisted");
    }
    const auto process=launch_playback(client_exe,ffmpeg,first,track,identity,replacement_point,trust.path);
    (void)first.offer_key(replacement);
    const auto ack=open_bootstrap_packet(Direction::client_to_server,first.receive(),first.scratch);
    expect(ack&&ack->header.type==Type::ack,"changed key attempt reaches negotiation");
    const auto deadline=std::chrono::steady_clock::now()+2s;
    int status=0;
    while((status=mssv_session_poll_exit(process.get()))==0&&std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(10ms);
    int kind=0,code=0;
    expect(status==1&&mssv_session_exit_result(process.get(),&kind,&code)==1&&
        kind==MSSV_SESSION_EXIT_CODE&&code==1,"changed key terminates the client");
    pollfd socket{first.fd.value,POLLIN,0};
    expect(poll(&socket,1,0)==0,"changed key never receives clientinit");
    expect(read_key(first)==first_key,"changed key cannot overwrite the stored key");
}
} // namespace

int main(int argc,char** argv)
{
    const bool sustained=argc==4&&std::string_view(argv[3])=="--sustain";
    const bool trust=argc==4&&std::string_view(argv[3])=="--endpoint-trust";
    const bool guarded=argc==4&&std::string_view(argv[3])=="--guarded";
    if((argc!=3&&!sustained&&!trust&&!guarded)||std::signal(SIGPIPE,SIG_IGN)==SIG_ERR) return 2;
    try {
        if(argc==3&&std::string_view(argv[2])=="--observe-key"){
            verify_key_observation(argv[1],false);
            verify_key_observation(argv[1],true);
            std::cout<<"local observer: legacy and modern public point captured without session activation\n";
            return 0;
        }
        if(trust){
            verify_endpoint_trust(argv[1],argv[2]);
            std::cout<<"endpoint trust: independent keys, confirmed persistence and mismatched-key rejection\n";
            return 0;
        }
        if(guarded){
            for(const auto scenario:{GuardCase::correct,GuardCase::wrong_channel,GuardCase::wrong_uid,
                GuardCase::move_before_snapshot,GuardCase::move,GuardCase::leave,GuardCase::deleted})
                verify_guarded_playback(argv[1],argv[2],scenario);
            std::cout<<"guarded loopback: correct snapshot, rejected channel/UID, pre-snapshot move, move/leave/delete revocation\n";
            return 0;
        }
        LoopbackPeer peer;
        verify_playback(argv[1],argv[2],peer,sustained);
        std::cout<<"native executable: confirmed UDP session, "
            <<(sustained?"1600 stereo Opus packets over 32 seconds with authenticated probes":"20 stereo Opus packets")
            <<", non-silent audio, clean exit\n";
        return 0;
    } catch(const std::exception& e){
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
