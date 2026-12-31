// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_connection_poll_set.h"
#include "mssv/native_bot_registry.h"
#include "mssv/native_bot_lifecycle.h"
#include "mssv/native_bot_catalog.h"
#include "mssv/native_bot_json.h"
#include "mssv/native_bot_route.h"
#include "mssv/native_api_auth.h"
#include "mssv/native_bot_read_api.h"
#include "mssv/native_http_read_request.h"
#include "mssv/native_http_read_response.h"
#include "mssv/native_http_read_connection.h"
#include "mssv/native_http_local_pool.h"
#include "mssv/native_service_poll.h"
#include <sys/un.h>
#include "mssv/ts_connection_work_queue.h"
#include "mssv/ts_playback_bindings.h"
#include "mssv/ts_playback_probe.h"
#include "mssv/ts_guarded_playback_owner.h"
#include "mssv/ts_runtime_poll.h"
#include "mssv/ts_voice_delivery_window.h"
#ifdef MSSV_TEST_OWNED_FFMPEG
#include <opus.h>
#include "mssv/native_voice_transport_observer.h"
#include <csignal>
#include <sys/stat.h>
#include <sys/wait.h>
#endif
#ifdef MSSV_TEST_DAEMON_HTTPS
#include <openssl/ssl.h>
#endif
#include <iostream>
#include <string>
#include <poll.h>
#include <stdexcept>
namespace {
using namespace mssv::ts;
void expect(bool v,const char* m){if(!v)throw std::runtime_error(m);}
struct Fd {int fd;~Fd(){if(fd>=0)(void)::close(fd);}};
void readable(int fd)
{
    pollfd p{fd,POLLIN,0};expect(poll(&p,1,1000)==1&&(p.revents&POLLIN),"loopback readable");
}


void shared_playback_probe_epochs()
{
    struct Set {
        using Time=InitState::Time;
        std::array<std::uint32_t,2> codes{};
        std::array<unsigned,2> calls{};
        TrackedSendResult request(ConnectionPollHandle h,std::uint64_t,std::uint64_t,Time,
            std::string_view name,std::span<const CommandField> fields,std::uint64_t token,
            std::uint64_t,std::span<char>) noexcept
        {
            if(h.slot>=2||name!="clientinfo"||fields.size()!=1||fields[0].key!="clid"||
                fields[0].value!=(h.slot?"8":"7"))return {TrackedSendStatus::rejected,{}};
            ++calls[h.slot];return {TrackedSendStatus::staged,CommandRequest{++codes[h.slot],token,100}};
        }
    } set;
    PlaybackProbe a,b;
    constexpr ConnectionPollHandle ha{0,1},hb{1,1};
    constexpr std::string_view ua="AAAAAAAAAAAAAAAAAAAAAAAAAAA=",ub="BBBBBBBBBBBBBBBBBBBBBBBBBBB=";
    const auto make_item=[](ConnectionPollHandle h,std::uint64_t epoch,std::uint64_t attempt){
        ConnectionPollItem i{};i.handle=h;i.plan.epoch=epoch;i.plan.phase=ReconnectPhase::attempt;
        i.plan.transport.emplace();i.plan.transport->attempt=attempt;
        i.plan.transport->phase=OwnedConnectionPhase::connected;i.plan.confirm=true;return i;
    };
    auto ia=make_item(ha,1,1),ib=make_item(hb,1,1);
    expect(a.begin_attempt(ha,1,1,42,ua)&&b.begin_attempt(hb,1,1,43,ub),"probe independent attempts");
    auto ca=a.context(ia),cb=b.context(ib);
    const CommandSessionMessage confirmed{SessionGateOutput::confirmed,0,{}};
    expect(!a.confirm(ia)&&PlaybackProbe::receive(&ca,Type::command,confirmed,"initserver aclid=7")&&
        PlaybackProbe::receive(&cb,Type::command,confirmed,"initserver aclid=8")&&
        a.confirm(ia)&&b.confirm(ib),"probe authenticated confirmation before proof");
    ia.plan.phase=ib.plan.phase=ReconnectPhase::connected;ia.plan.confirm=ib.plan.confirm=false;
    std::array<char,128> scratch{};
    expect(a.request(set,ia.plan,{},scratch)==TrackedSendStatus::staged&&
        b.request(set,ib.plan,{},scratch)==TrackedSendStatus::staged&&
        a.request(set,ia.plan,{},scratch)==TrackedSendStatus::busy&&
        a.pending()&&b.pending()&&!a.guard().permits(1)&&!b.guard().permits(1),
        "probe independent ordered request lanes");
    const auto complete=[](std::uint32_t code,std::string_view body){
        CommandSessionMessage m{SessionGateOutput::application,0,{}};
        m.response=ResponseResult{ResponseInput::completed,CommandRequest{code,PlaybackProbe::token,100},
            CommandErrorView{},body};return m;
    };
    const auto ar=complete(1,"cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    const auto br=complete(1,"cid=43 client_unique_identifier=BBBBBBBBBBBBBBBBBBBBBBBBBBB=");
    auto wrong=a.context(ib);
    expect(!PlaybackProbe::receive(&wrong,Type::command,br,"error id=0 msg=ok return_code=1")&&
        a.pending()&&b.pending(),"cross-connection callback ignored even for matching token/code");
    expect(PlaybackProbe::receive(&ca,Type::command,ar,"error id=0 msg=ok return_code=1")&&
        a.guard().permits(1)&&!a.pending()&&b.pending()&&!b.guard().permits(1),
        "first response cannot authorize second probe");
    expect(PlaybackProbe::receive(&cb,Type::command,br,"error id=0 msg=ok return_code=1")&&
        b.guard().permits(1),"second response authorizes second probe");
    expect(a.request(set,ia.plan,{},scratch)==TrackedSendStatus::staged&&
        !PlaybackProbe::receive(&ca,Type::command,ar,"error id=0 msg=ok return_code=1")&&
        !a.guard().permits(1)&&b.guard().permits(1),"old code cannot satisfy periodic probe");
    expect(a.close(ha,1,1)&&!a.close(ha,1,1),"probe close once");
    expect(!a.begin_attempt(ha,1,1,42,ua)&&a.begin_attempt(ha,2,2,42,ua),"fresh epoch required");
    auto fresh=make_item(ha,2,2);auto fc=a.context(fresh);
    expect(!PlaybackProbe::receive(&ca,Type::command,confirmed,"initserver aclid=7")&&
        PlaybackProbe::receive(&fc,Type::command,confirmed,"initserver aclid=7")&&a.confirm(fresh),
        "stale confirmation cannot change fresh attempt");
    fresh.plan.phase=ReconnectPhase::connected;fresh.plan.confirm=false;
    set.codes[0]=0; // real command codes restart after a fresh transport
    expect(a.request(set,fresh.plan,{},scratch)==TrackedSendStatus::staged&&
        !PlaybackProbe::receive(&ca,Type::command,ar,"error id=0 msg=ok return_code=1")&&
        !a.close(ha,1,1)&&a.pending()&&!a.guard().permits(2),
        "stale result with reused return code cannot authorize fresh transport");
    expect(PlaybackProbe::receive(&fc,Type::command,ar,"error id=0 msg=ok return_code=1")&&
        a.guard().permits(2)&&b.guard().permits(1),"fresh independent snapshot");
    expect(a.request(set,fresh.plan,{},scratch)==TrackedSendStatus::staged&&
        !PlaybackProbe::receive(&fc,Type::command,complete(2,"cid=99 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA="),
            "error id=0 msg=ok return_code=2")&& !a.guard().permits(2)&&b.guard().permits(1),
        "periodic wrong channel revokes only matching connection");
    expect(a.close(ha,2,2)&&b.close(hb,1,1),"probe cleanup");
}

void shared_guarded_playback_bindings()
{
    using namespace mssv;
    struct Player {
        using Packet=NativePlaybackSession::Packet;
        using Action=NativePlaybackSession::Action;
        using Step=NativePlaybackSession::Step;
        unsigned ticks=0;
        void pause() noexcept {}
        void resume() noexcept {}
        Step tick(std::uint64_t now,Packet& out) noexcept {
            ++ticks;out.size=1;out.bytes[0]=1;
            Step step{};step.action=Action::packet;step.deadline_ns=now+20'000'000;return step;
        }
    };
    struct Set {
        using Time=InitState::Time;
        std::array<ConnectionPollHandle,2> handles{{{0,1},{1,1}}};
        std::array<std::uint64_t,2> epochs{{1,1}},attempts{{1,1}};
        std::array<unsigned,2> calls{},sent{},discarded{};
        std::array<bool,2> busy{{true,true}},commands{},unavailable{};
        std::optional<OwnedReconnectPlan> snapshot(ConnectionPollHandle h,Time) const noexcept {
            if(h.slot>=handles.size()||h!=handles[h.slot]||unavailable[h.slot])return std::nullopt;
            OwnedReconnectPlan p{};p.epoch=epochs[h.slot];p.phase=ReconnectPhase::connected;
            p.transport.emplace();p.transport->attempt=attempts[h.slot];
            p.transport->phase=OwnedConnectionPhase::connected;
            p.transport->normal_command=commands[h.slot];return p;
        }
        VoiceStageStatus stage_voice(ConnectionPollHandle h,std::uint64_t e,std::uint64_t a,
            Time now,VoiceCodec,std::span<const std::uint8_t>) noexcept {
            const auto p=snapshot(h,now);
            if(!p||p->epoch!=e||p->transport->attempt!=a)return VoiceStageStatus::not_ready;
            ++calls[h.slot];
            if(busy[h.slot])return VoiceStageStatus::busy;
            ++sent[h.slot];return VoiceStageStatus::staged;
        }
        bool discard_staged_voice(ConnectionPollHandle h,std::uint64_t e,std::uint64_t a,Time now) noexcept {
            const auto p=snapshot(h,now);
            if(!p||p->epoch!=e||p->transport->attempt!=a)return false;
            ++discarded[h.slot];return true;
        }
    } set;
    using R=PlaybackReactor<Player,2>;
    Player a,b,replacement;
    ChannelPlaybackGuard ga,gb;
    R reactor;
    PlaybackBindings<Set,R> bindings(set,reactor);
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    ResponseResult snapshot{ResponseInput::completed,CommandRequest{1,7,100},CommandErrorView{}};
    snapshot.body="cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const auto h0=set.handles[0],h1=set.handles[1];
    const auto now=Set::Time{};
    expect(ga.begin(1,7,42,7,uid)&&gb.begin(1,7,42,7,uid),"two independent guards");
    expect(!bindings.attach(h0,1,1,now,a,VoiceCodec::opus_music,ga),"no attachment before snapshot");
    expect(ga.confirm_snapshot(1,snapshot)&&gb.confirm_snapshot(1,snapshot),"both snapshots verified");
    expect(!bindings.attach(h0,1,2,now,a,VoiceCodec::opus_music,ga),"wrong attempt rejected");
    set.commands[0]=true;
    expect(!bindings.attach(h0,1,1,now,a,VoiceCodec::opus_music,ga),"admitted commands gate attachment");
    set.commands[0]=false;
    const auto at=bindings.attach(h0,1,1,now,a,VoiceCodec::opus_music,ga);
    const auto bt=bindings.attach(h1,1,1,now,b,VoiceCodec::opus_music,gb);
    expect(at&&bt&&!bindings.attach(h0,1,1,now,replacement,VoiceCodec::opus_music,ga),"unique bindings");
    expect(bindings.run_ready(0,now)&&set.calls[0]==1&&set.calls[1]==1,"both packets held independently");
    ConnectionDispatch sent{ConnectionDispatchKind::io,OwnedConnectionIo{}};
    sent.io->datagram_sent=true;
    ConnectionPollItem first{h0,*set.snapshot(h0,now)},second{h1,*set.snapshot(h1,now)};
    set.busy={false,false};
    set.commands[0]=true;
    expect(bindings.notify_after_send(first,sent)&&bindings.notify_after_send(second,sent)&&
        bindings.run_ready(1,now)&&set.sent[0]==0&&set.sent[1]==1&&set.calls[0]==1,
        "pending command defers only its own ready held packet");
    set.commands[0]=false;set.unavailable[0]=true;
    expect(bindings.run_ready(2,now)&&set.calls[0]==1,"leased or unavailable transport not ticked");
    set.unavailable[0]=false;
    ga.close(1);
    expect(bindings.run_ready(3,now)&&set.calls[0]==1&&
        reactor.outcome(*at)->state==R::State::blocked,"revoked held packet never stages");
    // Even a direct reactor call cannot stage revoked audio: the sink
    // independently rechecks the guard. Owner will normally detach first.
    expect(reactor.run_ready(3)&&set.calls[0]==1&&
        reactor.outcome(*at)->state==R::State::failed,"sink independently rejects revoked packet");
    expect(bindings.detach(h0,*at),"detach revoked attachment");
    ++set.epochs[0];++set.attempts[0];
    expect(ga.begin(2,7,42,7,uid)&&!bindings.attach(h0,2,2,now,replacement,VoiceCodec::opus_music,ga),
        "new epoch needs new snapshot");
    expect(ga.confirm_snapshot(2,snapshot),"new epoch confirmed");
    const auto fresh=bindings.attach(h0,2,2,now,replacement,VoiceCodec::opus_music,ga);
    expect(fresh&&*fresh!=*at&&!bindings.detach(h0,*at)&&!bindings.notify_after_send(first,sent),
        "old token and send receipt cannot affect replacement");
    expect(bindings.run_ready(4,now)&&set.sent[0]==1&&replacement.ticks==1&&set.sent[1]==1,
        "replacement sends only its newly generated packet");
    expect(!set.discard_staged_voice(h0,1,1,now)&&set.discarded[0]==0,
        "stale transport cannot discard replacement voice");
    expect(bindings.retire(h0,*fresh,now)&&bindings.retire(h1,*bt,now)&&
        set.discarded[0]==1&&set.discarded[1]==1,"shared track retirement discards only matching voice");
}


#ifdef MSSV_TEST_OWNED_FFMPEG
// Two real localhost UDP peers, separate server/client keys and command
// sequences. The test drives both clients on one queue and one reactor.
// Synthetic media and a deliberately injected owner-classified timeout;
// no external endpoints, credentials or production retry policy changes.
struct SharedMediaPeer {
    using Decoder=std::unique_ptr<OpusDecoder,decltype(&opus_decoder_destroy)>;
    Fd fd{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    sockaddr_in local{},remote{};
    Identity server;
    PublicPoint pin{},client_point{};
    ClientUid uid{};
    CryptoMaterial material;
    Decoder decoder{nullptr,opus_decoder_destroy};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,normal_outgoing_limit> wire{};
    std::uint16_t client_id;
    std::uint64_t channel;
    unsigned attempt=1,phase=0,packets=0;
    VoiceDeliveryWindow<128> delivery;
    const std::size_t expected_packets;
    bool audible=false,body_acked=false,proof_sent=false;
    bool structured_init=false;
    std::string_view structured_nickname="shared bot",structured_offset="37";

    SharedMediaPeer(Identity& client,std::uint8_t key,std::uint16_t id,std::uint64_t cid)
        :client_id(id),channel(cid),expected_packets(id==7?20:100)
    {
        expect(fd.fd>=0,"shared peer socket");
        local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        expect(bind(fd.fd,reinterpret_cast<const sockaddr*>(&local),sizeof(local))==0,"shared peer bind");
        socklen_t len=sizeof(local);
        expect(getsockname(fd.fd,reinterpret_cast<sockaddr*>(&local),&len)==0,"shared peer address");
        std::array<std::uint8_t,32> scalar{};scalar.back()=key;
        expect(client.import_scalar(scalar)&&client.public_point(client_point)&&client.uid(uid),
            "shared peer client identity");
        scalar.back()=static_cast<std::uint8_t>(key+2);
        expect(server.import_scalar(scalar)&&server.public_point(pin),"shared peer independent server key");
        reset_decoder();
        expect(delivery.begin(0,expected_packets),"shared receiver delivery window");
    }
    void reset_decoder(){
        int error=OPUS_OK;decoder.reset(opus_decoder_create(48000,2,&error));
        expect(decoder&&error==OPUS_OK,"shared independent Opus decoder");
    }
    void reset_attempt(){
        ++attempt;phase=0;packets=0;audible=false;body_acked=false;proof_sent=false;remote={};
        material.reset();reset_decoder();
        delivery.reset();
        expect(delivery.begin(0,expected_packets),"shared receiver fresh epoch window");
    }
    void send(std::optional<std::size_t> size){
        expect(size&&sendto(fd.fd,wire.data(),*size,0,reinterpret_cast<const sockaddr*>(&remote),
            sizeof(remote))==static_cast<ssize_t>(*size),"shared peer sends");
    }
    void init_reply(std::span<const std::uint8_t> bytes){
        send(seal_init1_packet(Direction::server_to_client,
            Header{101,0,Type::init1,static_cast<std::uint8_t>(Flag::unencrypted)},bytes,wire));
    }
    void command(std::uint16_t id,std::string_view text){
        send(seal_encrypted_packet(material,Direction::server_to_client,Header{id,0,Type::command,0},
            Sequence{id,0},{reinterpret_cast<const std::uint8_t*>(text.data()),text.size()},wire));
    }
    void ack(std::uint16_t id,std::uint16_t target){
        send(seal_encrypted_packet(material,Direction::server_to_client,Header{id,0,Type::ack,0},
            Sequence{id,0},encode_ack(target),wire));
    }
    void finish_proof(){
        expect(phase==6&&body_acked&&!proof_sent,"shared terminal response after body ACK");
        command(3,"error id=0 msg=ok return_code=1");proof_sent=true;
    }
    void pump(std::optional<unsigned> stop_after={}){
        if(stop_after&&packets>=*stop_after)return;
        for(unsigned budget=0;budget<32;++budget){
            sockaddr_in source{};socklen_t len=sizeof(source);
            const auto n=recvfrom(fd.fd,raw.data(),raw.size(),MSG_DONTWAIT,
                reinterpret_cast<sockaddr*>(&source),&len);
            if(n<0){if(errno==EINTR)continue;expect(errno==EAGAIN||errno==EWOULDBLOCK,"shared peer receive");return;}
            expect(n>0&&len==sizeof(source)&&source.sin_addr.s_addr==htonl(INADDR_LOOPBACK)&&
                (!remote.sin_port||remote.sin_port==source.sin_port),"shared peer loopback source");
            remote=source;
            const auto bytes=std::span{raw}.first(static_cast<std::size_t>(n));
            const auto header=parse_datagram(Direction::client_to_server,bytes);
            expect(header.has_value(),"shared peer packet");
            if(phase<3){
                const auto init=open_init1_packet(Direction::client_to_server,bytes);
                expect(init&&init->payload.size()>=5&&init->payload[4]==2*phase,"shared peer Init1 sequence");
                if(phase==0){
                    std::array<std::uint8_t,21> echo{};echo[0]=1;echo.back()=7;init_reply(echo);
                }else if(phase==1){
                    std::array<std::uint8_t,init_challenge_size> challenge{};
                    challenge[0]=3;challenge[64]=3;challenge[128]=17;challenge[132]=3;init_reply(challenge);
                }else{
                    expect(init->payload.size()>init_reply_prefix_size,"shared identity reply");
                    const auto cmd=init->payload.subspan(init_reply_prefix_size);
                    ParsedCommandText parsed{};InitAlpha alpha{},beta{};
                    beta.fill(static_cast<std::uint8_t>(client_id+attempt));
                    expect(handshake_detail::parse({reinterpret_cast<const char*>(cmd.data()),cmd.size()},
                        "clientinitiv",4,parsed)&&handshake_detail::decode(handshake_detail::field(parsed,"alpha"),alpha)==alpha.size(),
                        "shared peer actual alpha");
                    std::array<char,108> omega{};
                    std::array<unsigned char,17> a64{},b64{};
                    const auto size=server.public_base64(omega);
                    expect(size&&EVP_EncodeBlock(a64.data(),alpha.data(),10)==16&&EVP_EncodeBlock(b64.data(),beta.data(),10)==16,
                        "shared negotiation fields");
                    const std::string offer=std::string("initivexpand alpha=")+reinterpret_cast<const char*>(a64.data())+
                        " beta="+reinterpret_cast<const char*>(b64.data())+" omega="+std::string(omega.data(),*size);
                    SharedSecret secret{};
                    expect(server.legacy_shared_secret(client_point,secret)&&material.initialize(alpha,beta,secret),
                        "shared independent session keys");
                    send(seal_bootstrap_packet(Direction::server_to_client,Header{0,0,Type::command,0},
                        {reinterpret_cast<const std::uint8_t*>(offer.data()),offer.size()},wire));
                }
                ++phase;continue;
            }
            if(phase==3){
                const auto init=open_bootstrap_packet(Direction::client_to_server,bytes,scratch);
                expect(init&&init->header.type==Type::ack&&init->size==2&&read_be16(scratch.data())==0,
                    "shared negotiation ACK");++phase;continue;
            }
            if(header->header.type==Type::voice){
                expect(phase==6&&proof_sent&&body_acked,"no voice before terminal membership proof");
                const auto v=open_plain_packet(material,Direction::client_to_server,bytes);
                expect(v&&v->header.client_id==client_id&&v->header.packet_id==packets&&
                    v->payload.size()>3&&read_be16(v->payload.data())==packets&&v->payload[2]==5,
                    "shared peer voice route and sequence");
                std::array<opus_int16,1920> pcm{};
                const auto audio=v->payload.subspan(3);
                expect(opus_decode(decoder.get(),audio.data(),static_cast<opus_int32>(audio.size()),pcm.data(),960,0)==960,
                    "shared peer independent Opus decode");
                audible=audible||std::any_of(pcm.begin(),pcm.end(),[](auto value){return value>100||value< -100;});
                expect(delivery.observe(v->header.packet_id)==VoiceDeliveryWindow<128>::Input::unique,
                    "shared receiver unique voice packet");
                ++packets;
                if(stop_after&&packets>=*stop_after)return;
                continue;
            }
            const auto opened=open_encrypted_packet(material,Direction::client_to_server,0,bytes,scratch);
            expect(opened.has_value(),"shared peer encrypted command or ACK");
            if(opened->header.type==Type::ack){
                expect(opened->size==2,"shared peer ACK payload");
                const auto target=read_be16(scratch.data());
                expect(target>=1&&target<=3,"shared peer expected ACK");
                if(target==2)body_acked=true;
                continue;
            }
            expect(opened->header.type==Type::command,"shared peer command lane");
            const std::string_view text(reinterpret_cast<const char*>(scratch.data()),opened->size);
            if(phase==4){
                expect(opened->header.packet_id==1,"shared clientinit sequence");
                if(structured_init){
                    ParsedCommandText p{};
                    expect(parse_command_text(text,CommandTextKind::named,p)&&p.name=="clientinit",
                        "parse structured clientinit");
                    const auto matches=[&](std::string_view key,std::string_view value){
                        std::array<char,128> decoded{};
                        const auto n=unescape_command_value(handshake_detail::field(p,key),decoded);
                        return n&&std::string_view(decoded.data(),*n)==value;
                    };
                    expect(
                        p.row_count==1&&p.field_count==14&&
                        matches("client_nickname",structured_nickname)&&
                        matches("client_version","3.5.3 [Fixture]")&&
                        matches("client_platform","Linux")&&
                        matches("client_version_sign","fixture-signature")&&
                        matches("client_default_channel","/"+std::to_string(channel))&&
                        matches("client_default_channel_password","")&&
                        matches("client_server_password","AAAAAAAAAAAAAAAAAAAAAAAAAAA=")&&
                        matches("client_key_offset",structured_offset)&&matches("hwid",{uid.data(),uid.size()}),
                        "daemon assembled clientinit from fields and the selected identity");
                }else{
                    expect(text=="clientinit client_nickname=shared","shared clientinit");
                }
                ack(0,1);command(1,"initserver aclid="+std::to_string(client_id));++phase;
            }else{
                expect(phase==5&&opened->header.packet_id==2&&opened->header.client_id==client_id,"shared self query");
                ParsedCommandText parsed{};
                expect(handshake_detail::parse(text,"clientinfo",2,parsed)&&
                    handshake_detail::field(parsed,"clid")==std::to_string(client_id)&&
                    handshake_detail::field(parsed,"return_code")=="1","shared exact self query");
                ack(1,2);
                std::array<char,256> body{};
                const auto cid=std::to_string(channel);
                const std::array<CommandField,2> fields{{{"cid",cid},{"client_unique_identifier",{uid.data(),uid.size()}}}};
                const auto size=build_command_text("body",fields,body);
                expect(size&&*size>5,"shared snapshot body");
                command(2,{body.data()+5,*size-5});++phase;
            }
        }
    }
};

enum class DaemonSource { wav,mp3,http,radio,https,https_wrong_name,https_untrusted };

void native_daemon_autoplay(const char* executable,const char* decoder_path,bool matching_channel,
    DaemonSource source=DaemonSource::wav,bool structured_init=false,bool multiple=false,
    bool duplicate_identity=false)
{
    using namespace std::chrono_literals;
    using Clock=InitState::Clock;
    // The integration fixture uses the same explicit decoder for encoding,
    // the ordinary daemon launcher and the multi-profile marker launcher.
    // The real daemon's default path and admission policy remain unchanged.
    const std::string_view decoder_name(decoder_path);
    expect(!decoder_name.empty()&&decoder_name.front()=='/'&&
        decoder_name.find_first_of("'\r\n")==std::string_view::npos&&
        access(decoder_path,X_OK)==0,"absolute executable fixture decoder");
    const bool live=source==DaemonSource::radio;
    const bool deny_tls=source==DaemonSource::https_wrong_name||source==DaemonSource::https_untrusted;
    const bool tls=source==DaemonSource::https||deny_tls;
    const bool remote=source==DaemonSource::http||live||tls;
    struct TempFile {
        char path[40]="/tmp/mssv-native-daemon-XXXXXX";
        Fd writer{mkstemp(path)};
        const bool created=writer.fd>=0;
        ~TempFile(){if(created)(void)unlink(path);}
        void fill(std::string_view bytes) const
        {
            expect(writer.fd>=0,"autoplay temporary file");
            while(!bytes.empty()){
                const auto n=write(writer.fd,bytes.data(),bytes.size());
                if(n<0&&errno==EINTR)continue;
                expect(n>0,"autoplay write temporary file");
                bytes.remove_prefix(static_cast<std::size_t>(n));
            }
        }
    } track,credential,config;
    unsigned char wave_header[]={
        'R','I','F','F',0x24,0x2c,1,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
        1,0,2,0,0x80,0xbb,0,0,0x00,0xee,2,0,4,0,16,0,
        'd','a','t','a',0,0x2c,1,0};
    track.fill({reinterpret_cast<const char*>(wave_header),sizeof(wave_header)});
    std::array<char,48000*4*2/5> pcm{};
    for(std::size_t i=0;i<pcm.size();i+=4){
        const auto sample=static_cast<std::uint16_t>((i/4%240<120)?4000:-4000);
        pcm[i]=pcm[i+2]=static_cast<char>(sample&0xff);
        pcm[i+1]=pcm[i+3]=static_cast<char>(sample>>8);
    }
    track.fill({pcm.data(),pcm.size()});
    for(const auto fd:{track.writer.fd,credential.writer.fd,config.writer.fd})
        expect(fcntl(fd,F_SETFD,FD_CLOEXEC)==0,"keep writable descriptors out of daemon");

    const auto wait_fixture_child=[](pid_t pid,const char* message){
        expect(pid>0,message);
        int status=0;
        pid_t finished;
        do {finished=waitpid(pid,&status,0);} while(finished<0&&errno==EINTR);
        expect(finished==pid&&WIFEXITED(status)&&WEXITSTATUS(status)==0,message);
    };
    std::string input=track.path;
    std::optional<TempFile> encoded_track;
    if(source==DaemonSource::mp3){
        encoded_track.emplace();
        expect(encoded_track->writer.fd>=0&&fcntl(encoded_track->writer.fd,F_SETFD,FD_CLOEXEC)==0,
            "MP3 output file");
        const auto pid=fork();
        if(pid==0){
            execl(decoder_path,"ffmpeg","-v","error","-nostdin","-y","-i",track.path,
                "-c:a","libmp3lame","-f","mp3",encoded_track->path,static_cast<char*>(nullptr));
            _exit(127);
        }
        wait_fixture_child(pid,"encode a gapless local MP3 fixture");
        input=encoded_track->path;
    }

    Fd http_listener{-1},http_client{-1};
    std::string http_request,http_response;
    std::size_t http_sent=0;
    bool origin_contacted=false;
#ifdef MSSV_TEST_DAEMON_HTTPS
    std::optional<TempFile> certificate,key;
    std::unique_ptr<SSL_CTX,decltype(&SSL_CTX_free)> tls_context(nullptr,&SSL_CTX_free);
    std::unique_ptr<SSL,decltype(&SSL_free)> session(nullptr,&SSL_free);
    if(tls){
        certificate.emplace();
        key.emplace();
        for(const auto fd:{certificate->writer.fd,key->writer.fd})
            expect(fd>=0&&fcntl(fd,F_SETFD,FD_CLOEXEC)==0,"private TLS fixture files");
        const auto pid=fork();
        if(pid==0){
            const Fd quiet{open("/dev/null",O_WRONLY|O_CLOEXEC)};
            if(quiet.fd<0||dup2(quiet.fd,STDERR_FILENO)<0)_exit(126);
            const bool wrong_name=source==DaemonSource::https_wrong_name;
            execl("/usr/bin/openssl","openssl","req","-x509","-newkey","ec",
                "-pkeyopt","ec_paramgen_curve:prime256v1","-noenc","-days","1",
                "-subj",wrong_name?"/CN=127.0.0.2":"/CN=127.0.0.1",
                "-addext",wrong_name?"subjectAltName=IP:127.0.0.2":"subjectAltName=IP:127.0.0.1",
                "-keyout",key->path,"-out",certificate->path,static_cast<char*>(nullptr));
            _exit(127);
        }
        wait_fixture_child(pid,"create disposable TLS origin certificate");
        tls_context.reset(SSL_CTX_new(TLS_server_method()));
        expect(tls_context&&SSL_CTX_use_certificate_file(tls_context.get(),certificate->path,SSL_FILETYPE_PEM)==1&&
            SSL_CTX_use_PrivateKey_file(tls_context.get(),key->path,SSL_FILETYPE_PEM)==1,
            "load TLS origin certificate");
    }
#endif
    if(remote){
        http_listener.fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
        sockaddr_in local{};
        local.sin_family=AF_INET;
        local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        socklen_t len=sizeof(local);
        expect(http_listener.fd>=0&&bind(http_listener.fd,reinterpret_cast<const sockaddr*>(&local),len)==0&&
            listen(http_listener.fd,1)==0&&getsockname(http_listener.fd,reinterpret_cast<sockaddr*>(&local),&len)==0,
            "local HTTP audio origin");
        input=std::string(tls?"https://127.0.0.1:":"http://127.0.0.1:")+
            std::to_string(ntohs(local.sin_port))+"/audio";
        http_response="HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nConnection: close\r\n";
        if(live){
            // Advertise a long stream. Keep the connection open after
            // the initial burst so playback must begin before EOF.
            wave_header[6]=wave_header[42]=64;
        }else{
            http_response+="Content-Length: "+std::to_string(sizeof(wave_header)+pcm.size())+"\r\n";
        }
        http_response+="\r\n";
        http_response.append(reinterpret_cast<const char*>(wave_header),sizeof(wave_header));
        http_response.append(pcm.data(),pcm.size());
        if(live)
            for(unsigned i=0;i<15;++i)http_response.append(pcm.data(),pcm.size());
    }
    const auto serve_http=[&]{
        if(http_listener.fd<0||http_sent==http_response.size())return;
        if(http_client.fd<0){
            http_client.fd=accept4(http_listener.fd,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK);
            if(http_client.fd<0){expect(errno==EAGAIN||errno==EINTR,"accept HTTP fixture");return;}
            origin_contacted=true;
#ifdef MSSV_TEST_DAEMON_HTTPS
            if(tls){
                session.reset(SSL_new(tls_context.get()));
                expect(session&&SSL_set_fd(session.get(),http_client.fd)==1,"start local TLS origin");
                SSL_set_accept_state(session.get());
            }
#endif
        }
#ifdef MSSV_TEST_DAEMON_HTTPS
        const auto handle_tls_wait=[&](int result){
            const int error=SSL_get_error(session.get(),result);
            if(error==SSL_ERROR_WANT_READ||error==SSL_ERROR_WANT_WRITE)return;
            expect(deny_tls&&http_request.empty(),"TLS origin closed before the HTTP request");
            session.reset();
            (void)close(http_client.fd);http_client.fd=-1;
            (void)close(http_listener.fd);http_listener.fd=-1;
        };
#endif
        if(!http_request.ends_with("\r\n\r\n")){
            std::array<char,4096> request{};
            ssize_t n=0;
#ifdef MSSV_TEST_DAEMON_HTTPS
            if(session){
                const int result=SSL_read(session.get(),request.data(),static_cast<int>(request.size()));
                if(result<=0){handle_tls_wait(result);return;}
                n=result;
            }else
#endif
            {
                n=recv(http_client.fd,request.data(),request.size(),0);
                if(n<0){expect(errno==EAGAIN||errno==EINTR,"read HTTP fixture");return;}
            }
            expect(n>0,"decoder sent an HTTP request");
            http_request.append(request.data(),static_cast<std::size_t>(n));
            expect(http_request.size()<=4096,"bounded HTTP request");
            if(!http_request.ends_with("\r\n\r\n"))return;
            expect(http_request.starts_with("GET /audio HTTP/1.1\r\n"),"fetch selected radio URL");
        }
        ssize_t n=0;
#ifdef MSSV_TEST_DAEMON_HTTPS
        if(session){
            const int result=SSL_write(session.get(),http_response.data()+http_sent,
                static_cast<int>(http_response.size()-http_sent));
            if(result<=0){handle_tls_wait(result);return;}
            n=result;
        }else
#endif
        {
            n=send(http_client.fd,http_response.data()+http_sent,http_response.size()-http_sent,MSG_NOSIGNAL);
            if(n<0){expect(errno==EAGAIN||errno==EINTR,"send HTTP audio");return;}
        }
        http_sent+=static_cast<std::size_t>(n);
        if(http_sent==http_response.size()&&!live){
#ifdef MSSV_TEST_DAEMON_HTTPS
            if(session){(void)SSL_shutdown(session.get());session.reset();}
#endif
            (void)close(http_client.fd);http_client.fd=-1;
            (void)close(http_listener.fd);http_listener.fd=-1;
        }
    };
    credential.fill("fixture:local-token\n");
    Identity identity;
    SharedMediaPeer peer(identity,1,7,42);
    const auto configure=[&](const TempFile& target,SharedMediaPeer& server,const Identity& key,
        std::string_view name,std::uint64_t channel,bool structured,std::uint64_t offset){
        server.structured_init=structured;
        std::array<char,225> encoded{};
        const auto size=structured?key.official_identity(offset,encoded):key.combined_base64(encoded);
        expect(size.has_value(),"autoplay synthetic identity");
        std::string hex;
        for(const auto byte:server.pin){
            constexpr std::string_view digits="0123456789abcdef";
            hex+=digits[byte>>4];hex+=digits[byte&15];
        }
        std::string body=std::string(name)+"\n127.0.0.1\n"+std::to_string(ntohs(server.local.sin_port))+
            "\nlegacy\n"+std::to_string(channel)+"\n"+hex+"\n"+std::string(encoded.data(),*size)+
            (structured?"\nfields\n":"\nclientinit client_nickname=shared\n")+input+"\n";
        if(structured)
            body+=std::string(server.structured_nickname)+"\n3.5.3 [Fixture]\nLinux\nfixture-signature\n/"+
                std::to_string(channel)+"\n\nAAAAAAAAAAAAAAAAAAAAAAAAAAA=\n";
        if(live)body+="radio\n";
        target.fill(body);
    };
    configure(config,peer,identity,"autoplay",matching_channel?42:43,structured_init,37);
    Identity second_identity;
    std::optional<SharedMediaPeer> second;
    std::optional<TempFile> second_config,decoder,decoder_marker;
    Fd second_profile{-1};
    if(multiple){
        second.emplace(second_identity,2,7,43);
        second->structured_nickname="another bot";
        second->structured_offset="59";
        second_config.emplace();
        decoder.emplace();
        decoder_marker.emplace();
        for(const auto fd:{second_config->writer.fd,decoder->writer.fd,decoder_marker->writer.fd})
            expect(fd>=0&&fcntl(fd,F_SETFD,FD_CLOEXEC)==0,"private multi-profile fixture files");
        if(duplicate_identity)
            configure(*second_config,peer,identity,"second",42,true,59);
        else
            configure(*second_config,*second,second_identity,"second",43,true,59);
        second_profile.fd=open(second_config->path,O_RDONLY);
        expect(second_profile.fd>=0,"open second profile");
        decoder->fill(std::string("#!/bin/sh\nprintf ffmpeg > '")+decoder_marker->path+
            "'\nexec '"+decoder_path+"' \"$@\"\n");
        expect(fchmod(decoder->writer.fd,0700)==0,"make test decoder launcher executable");
        (void)close(decoder->writer.fd);decoder->writer.fd=-1;
    }
    Fd secret{open(credential.path,O_RDONLY)},profile{open(config.path,O_RDONLY)};
    Fd listener{socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0)};
    expect(listener.fd>=0&&secret.fd>=0&&profile.fd>=0,"autoplay inherited descriptors");
    sockaddr_un address{};
    address.sun_family=AF_UNIX;
    const auto alias="mssv-daemon-autoplay-"+std::to_string(getpid())+(matching_channel?"-ok":"-deny");
    std::copy(alias.begin(),alias.end(),address.sun_path+1);
    expect(bind(listener.fd,reinterpret_cast<const sockaddr*>(&address),
        static_cast<socklen_t>(offsetof(sockaddr_un,sun_path)+1+alias.size()))==0&&
        listen(listener.fd,4)==0,"autoplay listen");
    int pipe[2]{};
    expect(pipe2(pipe,O_CLOEXEC|O_NONBLOCK)==0,"autoplay event pipe");
    Fd events{pipe[0]},writer{pipe[1]};
    const auto ls=std::to_string(listener.fd),cs=std::to_string(secret.fd),ps=std::to_string(profile.fd),
        extra=std::to_string(second_profile.fd);
    struct Child {
        pid_t pid;
        ~Child(){
            if(pid>0){(void)kill(pid,SIGKILL);while(waitpid(pid,nullptr,0)<0&&errno==EINTR){}}
        }
    } child{fork()};
    if(child.pid==0){
        if(dup2(writer.fd,STDOUT_FILENO)<0)_exit(126);
#ifdef MSSV_TEST_DAEMON_HTTPS
        if(tls){
            const int configured=source==DaemonSource::https_untrusted?unsetenv("SSL_CERT_FILE"):
                setenv("SSL_CERT_FILE",certificate->path,1);
            if(configured!=0)_exit(126);
        }
#endif
        if(setenv("MSSV_NATIVE_FFMPEG",decoder_path,1)!=0)_exit(126);
        if(multiple){
            if(setenv("MSSV_NATIVE_FFMPEG",decoder->path,1)!=0)_exit(126);
            execl(executable,executable,"--listener-fd",ls.c_str(),"--credential-fd",cs.c_str(),
                "--autoplay-fd",ps.c_str(),"--autoplay-fd",extra.c_str(),static_cast<char*>(nullptr));
            _exit(127);
        }
        execl(executable,executable,"--listener-fd",ls.c_str(),"--credential-fd",cs.c_str(),
            "--autoplay-fd",ps.c_str(),static_cast<char*>(nullptr));
        _exit(127);
    }
    expect(child.pid>0,"start actual Native Daemon");
    (void)close(writer.fd);writer.fd=-1;

    std::string log;
    const auto read_events=[&]{
        std::array<char,1024> buffer{};
        const auto n=read(events.fd,buffer.data(),buffer.size());
        if(n>0)log.append(buffer.data(),static_cast<std::size_t>(n));
        else expect(n==0||errno==EAGAIN||errno==EINTR,"read autoplay events");
        expect(log.size()<4096,"bounded event output");
    };
    if(duplicate_identity){
        int status=0;
        pid_t finished=0;
        const auto limit=Clock::now()+3s;
        while(Clock::now()<limit){
            finished=waitpid(child.pid,&status,WNOHANG);
            if(finished<0&&errno==EINTR)continue;
            if(finished!=0)break;
            poll(nullptr,0,10);
        }
        const bool rejected=finished==child.pid&&WIFEXITED(status)&&WEXITSTATUS(status)==2;
        if(finished==child.pid)child.pid=-1;
        expect(rejected,"duplicate endpoint identity rejected before daemon readiness");
        read_events();
        expect(log.empty(),"duplicate endpoint identity cannot publish readiness or playback");
        pollfd first_peer{peer.fd.fd,POLLIN,0};
        expect(poll(&first_peer,1,0)==0,
            "rejected startup sends no datagrams to the first loopback peer");
        return;
    }
    const std::string_view ready="MSSV_NATIVE_DAEMON_LOCAL_READY\nMSSV_NATIVE_AUTOPLAY_CONNECTING\n"
        "MSSV_NATIVE_AUTOPLAY_CONNECTED\n";
    const std::string expected=std::string(ready)+(matching_channel?
        "MSSV_NATIVE_AUTOPLAY_CHANNEL_VERIFIED\nMSSV_NATIVE_AUTOPLAY_PLAYING\n":
        "MSSV_NATIVE_AUTOPLAY_FAILED\n")+
        (deny_tls?"MSSV_NATIVE_AUTOPLAY_FAILED\n":
            matching_channel&&!live?"MSSV_NATIVE_AUTOPLAY_COMPLETED\n":"");
    const auto deadline=Clock::now()+7s;
    const auto events_match=[&](bool stopped){
        constexpr std::string_view stop="MSSV_NATIVE_DAEMON_LOCAL_STOPPED\n";
        const std::string_view actual=log;
        if(!multiple)
            return actual==(stopped?expected+(live?"MSSV_NATIVE_AUTOPLAY_CANCELLED\n":"")+
                std::string(stop):expected);
        constexpr std::string_view local="MSSV_NATIVE_DAEMON_LOCAL_READY\n";
        if(!actual.starts_with(local)||(stopped&&!actual.ends_with(stop)))return false;
        auto lines=actual.substr(local.size(),actual.size()-local.size()-(stopped?stop.size():0));
        std::array<std::string,2> sequence{};
        while(!lines.empty()){
            const auto nl=lines.find('\n');
            if(nl==std::string_view::npos)return false;
            const auto line=lines.substr(0,nl);
            const auto bot=line.ends_with(" bot=0")?0u:line.ends_with(" bot=1")?1u:2u;
            if(bot==sequence.size())return false;
            sequence[bot].append(line.substr(0,line.size()-6));
            sequence[bot]+='\n';
            lines.remove_prefix(nl+1);
        }
        const auto wanted=std::string_view(expected).substr(local.size());
        return sequence[0]==wanted&&sequence[1]==wanted;
    };
    while((!events_match(false)||(live&&peer.packets<20))&&Clock::now()<deadline){
        peer.pump(live?std::optional<unsigned>{20}:std::nullopt);
        if(peer.body_acked&&!peer.proof_sent)peer.finish_proof();
        if(second){
            second->pump();
            if(second->body_acked&&!second->proof_sent)second->finish_proof();
        }
        serve_http();
        pollfd fds[]={{peer.fd.fd,POLLIN,0},{events.fd,POLLIN,0}};
        (void)poll(fds,2,10);
        read_events();
    }
    if(!live)peer.pump();
    if(second)second->pump();
    const auto observed=peer.delivery.receipt();
    const char* case_name=tls?(source==DaemonSource::https?"https":
        source==DaemonSource::https_wrong_name?"wrong-name":"untrusted-ca"):
        live?"radio":remote?"http":source==DaemonSource::mp3?"mp3":
        matching_channel?"wav":"denied";
    std::cout<<"Native daemon fixture source="<<case_name<<" packets="<<peer.packets
        <<" expected_events="<<events_match(false)<<'\n';
    expect(events_match(false),"ordered and redacted daemon playback events");
    expect(matching_channel&&!deny_tls?(peer.packets==20&&peer.audible&&observed.unique==20&&
        !observed.missing&&!observed.duplicates&&!observed.reordered):peer.packets==0,
        "independent Opus decode or denied source");
    if(second){
        std::array<char,6> marker{};
        expect(second->packets==20&&second->audible&&second->delivery.receipt().unique==20&&
            pread(decoder_marker->writer.fd,marker.data(),marker.size(),0)==6&&
            std::string_view(marker.data(),marker.size())=="ffmpeg",
            "second bot retained its identity, nickname and channel and used the selected decoder");
    }
    if(deny_tls)
        expect(origin_contacted&&http_request.empty()&&http_sent==0,"reject TLS before requesting audio");
    else if(remote)
        expect(live?(http_sent>=sizeof(wave_header)+pcm.size()&&http_client.fd>=0):
            http_sent==http_response.size(),"HTTP origin served audio and radio stayed open");
    expect(kill(child.pid,SIGTERM)==0,"signal daemon after playback decision");
    const auto shutdown=Clock::now()+3s;
    int status=0;
    while(Clock::now()<shutdown){
        const auto stopped=waitpid(child.pid,&status,WNOHANG);
        if(stopped==child.pid){
            child.pid=-1;
            read_events();
            expect(WIFEXITED(status)&&WEXITSTATUS(status)==0&&events_match(true),"daemon clean shutdown");
            return;
        }
        expect(stopped==0||errno==EINTR,"wait for daemon exit");
        (void)poll(nullptr,0,10);
    }
    expect(false,"daemon shutdown deadline");
}

// Drive two independently negotiated transport epochs on a synthetic
// monotonic clock. No live peer, sleep, recording or implicit consent.
void authenticated_observer_timeout_reconnect()
{
    using namespace std::chrono_literals;
    using H=OwnedHandshakeStep;
    using I=UdpCommandInput;
    using Time=InitState::Time;
    Identity identity;
    SharedMediaPeer peer(identity,1,7,42);
    std::array<char,128> body{};
    auto connection=std::make_unique<OwnedConnection<2,2>>(identity,peer.pin,body);
    ReconnectConfig config;
    const std::array<std::string_view,1> delays{"100ms"};
    expect(config.set(ReconnectReason::timeout,delays),"observer retry delay");
    auto retry=std::make_unique<OwnedReconnect<2,2>>(*connection,config);
    auto now=Time{}+1s;
    const auto ticks=[&](){return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());};
    const auto launch=[&](){return ReconnectLaunch{
        reinterpret_cast<const sockaddr*>(&peer.local),sizeof(peer.local),
        ClientHandshakeMode::legacy,1,now+5s,"clientinit client_nickname=shared"};};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const auto confirm=[&](std::uint64_t epoch,std::uint64_t attempt){
        for(unsigned step=0;step<1000;++step){
            now+=1ms;peer.pump();
            const auto plan=retry->plan(now);
            expect(plan.epoch==epoch&&plan.transport&&plan.transport->attempt==attempt,
                "observer handshake current plan");
            const auto& p=*plan.transport;
            if(p.needs_work){
                const auto work=retry->service_work(epoch,attempt,now,0,1024);
                expect(work!=H::failed&&work!=H::stale&&work!=H::invalid,"observer handshake work");
            }else if(p.normal_command){
                const auto msg=retry->take(epoch,attempt,now,Type::command,assembled,text);
                expect(msg.status==SessionGateOutput::confirmed&&retry->confirmed(epoch,now),
                    "observer authenticated confirmation");
            }else if(p.write_interest||p.read_interest){
                const auto io=retry->service_io(epoch,attempt,now,p.read_interest,p.write_interest,raw,scratch);
                expect(io.step!=H::failed&&io.step!=H::stale&&io.step!=H::invalid,
                    "observer handshake I/O");
            }
            peer.pump();
            const auto next=retry->plan(now);
            if(next.phase==ReconnectPhase::connected&&next.transport&&
                !next.transport->write_interest&&peer.phase==5)return;
        }
        expect(false,"observer handshake bounded completion");
    };
    expect(retry->start(now,launch()),"observer initial connect");
    confirm(1,1);
    auto mixer=std::make_shared<NativeVoiceReceiveOwner>(50,4);
    auto first=std::make_shared<NativeVoiceTransportObserver>(mixer);
    expect(retry->attach_authenticated_voice(1,1,now,first)&&first->add_sender(1,8,ticks()),
        "observer initial explicit consent");
    int error=OPUS_OK;
    std::unique_ptr<OpusEncoder,decltype(&opus_encoder_destroy)> encoder(
        opus_encoder_create(48000,2,OPUS_APPLICATION_AUDIO,&error),opus_encoder_destroy);
    expect(encoder&&error==OPUS_OK,"observer reconnect encoder");
    std::array<opus_int16,1920> pcm{};
    std::array<std::uint8_t,1280> payload{};
    payload[3]=8;payload[4]=5;
    const auto size=opus_encode(encoder.get(),pcm.data(),960,payload.data()+5,1275);
    expect(size>0,"observer reconnect Opus");
    const auto make_voice=[&](std::uint16_t seq){
        return seal_encrypted_packet(peer.material,Direction::server_to_client,
            Header{seq,0,Type::voice,0},Sequence{seq,0},
            std::span{payload}.first(5+static_cast<std::size_t>(size)),peer.wire);};
    const auto read_voice=[&](std::uint64_t epoch,std::uint64_t attempt){
        readable(connection->plan(attempt,now)->fd);
        return retry->service_io(epoch,attempt,now,true,false,raw,scratch).input;};
    const auto old_size=make_voice(1);
    expect(old_size.has_value(),"old ciphertext");
    const auto old_wire=peer.wire;
    peer.send(old_size);
    expect(read_voice(1,1)==I::voice&&mixer->count(1).size==1,"old epoch decoder active");
    // Real session idle deadline, not merely an injected failure reason.
    now+=31s;
    expect(retry->service_io(1,1,now,false,false,raw,scratch).step==H::failed&&
        !connection->attempt()&&mixer->count(1).status==MSSV_VOICE_MIX_STALE&&
        !first->add_sender(1,8,ticks()),"idle timeout retires observer before failure report");
    expect(retry->failed(1,ReconnectReason::timeout,now)&&
        retry->phase()==ReconnectPhase::waiting,"timeout schedules retry");
    now+=100ms;peer.reset_attempt();
    expect(retry->retry(1,now,launch()),"observer replacement connect");
    confirm(2,2);
    auto second=std::make_shared<NativeVoiceTransportObserver>(mixer);
    expect(!retry->attach_authenticated_voice(1,1,now,first)&&
        retry->attach_authenticated_voice(2,2,now,second)&&
        !retry->detach_authenticated_voice(1,1)&&!first->add_sender(2,8,ticks())&&
        !retry->failed(1,ReconnectReason::timeout,now),"stale observer operations cannot retire replacement");
    std::array<std::uint8_t,3840> out{};
    expect(mixer->pull(2,out).size==0&&mixer->count(2).size==0,"replacement starts without old PCM");
    peer.wire=old_wire;peer.send(old_size);
    expect(read_voice(2,2)==I::ignored&&mixer->count(2).size==0,"old epoch ciphertext rejected");
    peer.send(make_voice(1));
    expect(read_voice(2,2)==I::voice&&mixer->count(2).size==0,"replacement does not inherit consent");
    expect(second->add_sender(2,8,ticks()),"replacement explicit consent");
    peer.send(make_voice(2));
    expect(read_voice(2,2)==I::voice&&mixer->count(2).size==1,"replacement decoder active");
    // Retain external observer and mixer references across transport destruction.
    retry.reset();connection.reset();
    expect(mixer->count(2).status==MSSV_VOICE_MIX_STALE&&
        mixer->pull(2,out).status==MSSV_VOICE_MIX_STALE&&
        !second->add_sender(2,8,ticks()),"connection destructor retires retained observer and mixer");
    std::cout<<"VOICE_OBSERVER_TIMEOUT_RECONNECT_PASS timeout, fresh transport, destructor\n";
}

void shared_authenticated_media_reconnect(const char* ffmpeg)
{
    authenticated_observer_timeout_reconnect();
    using namespace std::chrono_literals;
    using namespace mssv;
    using Clock=InitState::Clock;
    using Q=ConnectionWorkQueue<2,2,2,2,2>;
    using R=PlaybackReactor<NativePlaybackSession,2>;
    auto ia=std::make_unique<Identity>(),ib=std::make_unique<Identity>();
    SharedMediaPeer pa(*ia,1,7,42),pb(*ib,2,8,43);
    std::array<SharedMediaPeer*,2> peers{&pa,&pb};
    ReconnectConfig config;
    const std::array<std::string_view,1> delays{"100ms"};
    expect(config.set(ReconnectReason::timeout,delays),"shared fixture retry delay");
    using Lifecycle=NativeBotLifecycle<Q,R,2>;
    using Stop=Lifecycle::Stop;
    using Owner=Lifecycle::Owner;
    Lifecycle bots;
    auto& set=bots.connections();
    auto& reactor=bots.reactor();
    auto& bindings=bots.bindings();
    auto& queue=bots.queue();
    const auto a=bots.create(std::move(ia),pa.pin,config,pa.channel,"first","one.invalid",Clock::now(),false);
    const auto b=bots.create(std::move(ib),pb.pin,config,pb.channel,"second","two.invalid",Clock::now(),false);
    expect(a&&b&&bots.registry().size()==2,"shared lifecycle creates independent bots");
    const auto ha=bots.registry().transport(*a),hb=bots.registry().transport(*b);
    expect(ha&&hb&&ha->slot==0&&hb->slot==1,"shared actual connections registered");
    const std::array<ConnectionPollHandle,2> handles{*ha,*hb};
    auto& first=*bots.playback(*a);
    auto& second=*bots.playback(*b);
    std::array<Owner*,2> owners{&first,&second};
    RuntimePoll<Q,R> runtime;
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    const auto launch=[&](std::size_t i){
        const auto now=Clock::now();
        return ReconnectLaunch{reinterpret_cast<const sockaddr*>(&peers[i]->local),sizeof(sockaddr_in),
            ClientHandshakeMode::legacy,1,now+5s,"clientinit client_nickname=shared"};
    };
    expect(bots.connect(*a,Clock::now(),launch(0))&&bots.connect(*b,Clock::now(),launch(1))&&
        !bots.connect(*a,Clock::now(),launch(0)),"shared guarded owners connect once");
    const std::array<BotRegistration,2> registrations{*a,*b};
    const auto decoder_args=[](std::size_t i)->audio::FfmpegArgs {
        return {"-hide_banner","-nostdin","-loglevel","error","-cpucount","1",
            "-filter_threads","1","-threads","1","-f","lavfi","-i",
            i==0?"sine=frequency=440:sample_rate=48000:duration=0.4":"sine=frequency=660:sample_rate=48000:duration=2",
            "-ac","2","-ar","48000","-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"};
    };
    const auto request_media=[&](std::size_t i,Clock::time_point now){
        return bots.start_media(registrations[i],now,now+5s,ffmpeg,decoder_args(i));
    };
    expect(request_media(0,Clock::now())==Owner::Start::not_ready&&
        !first.media_requested()&&mssv_session_active_count()==0,"owner refuses premature decoder spawn");
    const auto nanos=[](Clock::time_point now){return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());};
    const auto deadline=Clock::now()+12s;
    std::optional<PlaybackProbe::Context> stale_context;
    std::optional<R::Token> stale_token;
    unsigned other_at_failure=0,first_packets=0;
    bool injected=false,retried=false,done=false,observed_lease=false;
    struct RetryFixture {
        SharedMediaPeer& peer;
        BotRegistration bot;
        bool& expected;
        bool launched=false;
    } retry_fixture{pa,*a,injected};
    const auto prepare_retry=[](void* context,BotRegistration bot,Clock::time_point now)
        ->std::optional<ReconnectLaunch>{
        auto& fixture=*static_cast<RetryFixture*>(context);
        expect(bot==fixture.bot&&fixture.expected&&!fixture.launched,"only the failed bot retries");
        fixture.peer.pump();
        fixture.peer.reset_attempt();
        fixture.launched=true;
        return ReconnectLaunch{reinterpret_cast<const sockaddr*>(&fixture.peer.local),sizeof(sockaddr_in),
            ClientHandshakeMode::legacy,1,now+5s,"clientinit client_nickname=shared"};
    };
    while(Clock::now()<deadline){
        for(auto* peer:peers)peer->pump();
        // Hold both terminal replies until a body ACK proves the
        // response has arrived. Explicitly require no decoder or voice yet.
        for(std::size_t i=0;i<2;++i){
            auto& peer=*peers[i];
            if(peer.body_acked&&!peer.proof_sent){
                expect(!owners[i]->token()&&!owners[i]->guard().permits(peer.attempt)&&peer.packets==0,
                    "shared body alone cannot authorize playback");
                peer.finish_proof();
            }
        }
        if(!injected&&pa.packets>=3&&pb.packets>=1&&pa.audible&&pb.audible&&first.token()&&second.token()){
            const auto now=Clock::now();const auto p=set.snapshot(*ha,now);
            expect(p&&p->transport&&p->epoch==1,"shared first epoch snapshot");
            ConnectionPollItem old{*ha,*p};
            stale_context=first.context(old);stale_token=first.token();
            first_packets=pa.packets;other_at_failure=pb.packets;
            // The test injects a classified timeout; the owner retires the
            // matching guard, attachment, transport and decoder in order.
            expect(bots.fail(*a,2,now,ReconnectReason::timeout)==Stop::stale&&first.token()&&
                bots.fail(*a,1,now,ReconnectReason::timeout)==Stop::pending,
                "classified timeout detaches media and queues process cleanup");
            expect(!first.token()&&!first.guard().permits(1)&&!set.snapshot(*ha,Clock::now())&&
                bots.erase(*a,now)==Stop::busy&&!bots.retry(*a,1,now,launch(0))&&
                second.guard().permits(1),
                "cleanup lease blocks reuse while the other session remains permitted");
            injected=true;
        }
        const auto round=runtime.run_once(queue,reactor,nanos(Clock::now()),10,1024,raw,scratch);
        expect(!round.error&&!round.polled.control_events,"shared owner poll");
        for(std::size_t j=0;j<round.count;++j){
            const auto& item=round.polled.items[j];
            const auto i=item.handle.slot;
            expect(i<2&&item.handle==handles[i],"shared dispatch routes by handle");
            if(!observed_lease&&round.dispatched[j].admission==Q::WorkAdmission::submitted){
                const auto bot=i==0?*a:*b;
                expect(bots.disconnect(bot,Clock::now())==Stop::busy&&
                    bots.erase(bot,Clock::now())==Stop::busy&&bots.registry().transport(bot)==item.handle,
                    "leased bot cannot be closed or released");
                observed_lease=true;
            }
        }
        expect(bots.drive_transport(round,prepare_retry,&retry_fixture)&&bots.run_audio(Clock::now()),
            "shared daemon owner applies transport decisions before the audio tick");
        if(retry_fixture.launched&&!retried){
            const auto fresh=set.snapshot(*ha,Clock::now());
            const CommandSessionMessage confirmation{SessionGateOutput::confirmed,0,{}};
            expect(fresh&&fresh->epoch==2&&fresh->transport&&
                !bots.retry(*a,1,Clock::now(),launch(0))&&
                stale_context&&!PlaybackProbe::receive(&*stale_context,Type::command,confirmation,"initserver aclid=7")&&
                stale_token&&!bindings.detach(*ha,*stale_token)&&!first.guard().permits(2),
                "shared stale callback and token rejected across actual retry");
            retried=true;
        }
        for(std::size_t i=0;i<2;++i){
            auto& owner=*owners[i];
            if(owner.token())continue;
            const auto now=Clock::now();
            const auto plan=set.snapshot(handles[i],now);
            if(!plan||plan->phase!=ReconnectPhase::connected||!plan->transport||owner.media_cleanup_pending())continue;
            if(!owner.media_requested()){
                if(!owner.media_can_start(now))continue;
                expect(request_media(i,now)==Owner::Start::pending&&!owner.token(),
                    "shared guarded owner queues decoder startup");
                continue;
            }
            const auto publication=owner.publish_media(now);
            expect(publication==Owner::Start::pending||
                (publication==Owner::Start::started&&owner.token()),
                "shared guarded owner publishes media after worker completion");
        }
        bool complete=retried;
        for(std::size_t i=0;i<2;++i){
            const auto token=owners[i]->token();
            if(!token){complete=false;continue;}
            const auto out=reactor.outcome(*token);
            expect(out&&out->state!=R::State::failed&&out->state!=R::State::idle,"shared media healthy");
            const auto p=set.snapshot(handles[i],Clock::now());
            complete=complete&&out->state==R::State::completed&&p&&p->transport&&!p->transport->write_interest;
        }
        if(complete){
            for(auto* peer:peers)peer->pump();
            done=true;break;
        }
    }
    expect(done&&injected&&retried&&observed_lease&&first_packets>=3&&first_packets<20&&
        pa.attempt==2&&pa.packets==20&&pa.audible&&pb.attempt==1&&pb.packets==100&&pb.audible&&
        pb.packets>other_at_failure,"shared real UDP reconnect and continuous unaffected playback");
    // Only completed streams have a known full expected count. The first
    // interrupted epoch is deliberately excluded from loss measurement.
    const auto da=pa.delivery.receipt(),db=pb.delivery.receipt();
    expect(da.expected==20&&da.unique==20&&da.missing==0&&da.duplicates==0&&
        da.reordered==0&&da.outside==0&&db.expected==100&&db.unique==100&&
        db.missing==0&&db.duplicates==0&&db.reordered==0&&db.outside==0,
        "shared independent receiver delivery receipts");
    std::cout<<"shared local voice delivery: restarted=20/20 uninterrupted=100/100 missing=0 duplicates=0 reordered=0\n";
    const auto connected=bots.registry().list(Clock::now());
    expect(connected.count==2&&connected.items[0].status==PanelBotStatus::connected&&
        connected.items[1].status==PanelBotStatus::connected,"lifecycle reports confirmed bot status");
    pa.command(4,"notifyclientmoved clid=7 ctid=84 reasonid=0");
    const auto revocation_deadline=Clock::now()+1s;
    while(first.token()&&Clock::now()<revocation_deadline){
        const auto round=runtime.run_once(queue,reactor,nanos(Clock::now()),10,1024,raw,scratch);
        expect(bots.drive_transport(round)&&bots.run_audio(Clock::now()),
            "shared daemon owner applies incoming channel revocation before the audio tick");
    }
    expect(!first.token()&&!first.guard().permits(2)&&!set.snapshot(*ha,Clock::now())&&
        bots.disconnect(*a,Clock::now())==Stop::busy&&second.token(),
        "revocation closes audio immediately while decoder cleanup owns the slot");
    const auto cleanup_deadline=Clock::now()+2s;
    while(!set.snapshot(*ha,Clock::now())&&Clock::now()<cleanup_deadline){
        const auto round=runtime.run_once(queue,reactor,nanos(Clock::now()),10,1024,raw,scratch);
        expect(bots.drive_transport(round)&&bots.run_audio(Clock::now()),
            "owner keeps polling during detached decoder cleanup");
    }
    const auto revoked=set.snapshot(*ha,Clock::now());
    expect(revoked&&revoked->phase==ReconnectPhase::stopped&&!revoked->transport&&
        !first.token()&&second.token()&&second.guard().permits(1),
        "channel revocation closes only the matching transport and media");
    std::cout<<"Native daemon owner: shared poll dispatch and isolated channel revocation PASS\n";
    expect(bots.disconnect(*a,Clock::now())==Stop::stopped&&
        bots.disconnect(*a,Clock::now())==Stop::stopped&&!first.token()&&second.token()&&
        bots.connect(*a,Clock::now(),launch(0))&&bots.erase(*a,Clock::now())==Stop::stopped&&
        !set.snapshot(*ha,Clock::now()),"disconnect, explicit reconnect and erase one bot");
    auto replacement_key=std::make_unique<Identity>();
    std::array<std::uint8_t,32> scalar{};
    scalar.back()=19;
    expect(replacement_key->import_scalar(scalar),"replacement synthetic identity");
    const auto replacement=bots.create(std::move(replacement_key),pa.pin,config,pa.channel,
        "first","one.invalid",Clock::now());
    expect(replacement&&replacement->id==a->id&&replacement->generation!=a->generation&&
        bots.erase(*a,Clock::now())==Stop::missing&&!bots.playback(*a)&&
        bots.registry().view(*replacement,Clock::now()).has_value(),
        "stale generation cannot operate on replacement");
    expect(bots.disconnect(*b,Clock::now())==Stop::pending&&
        bots.shutdown()&&queue.outstanding()==0&&bots.registry().size()==0&&
        !set.snapshot(*hb,Clock::now())&&mssv_session_active_count()==0&&
        !bots.connect(*replacement,Clock::now(),launch(0)),"shutdown closes workers, transports and decoders");
    std::cout<<"Native decoder cleanup: shared worker, fenced bot reuse and shutdown PASS\n";
    std::cout<<"Native bot lifecycle: leased ownership, reconnect, generation reuse and shutdown PASS\n";
    std::cout<<"shared authenticated UDP: two independent audible streams, fresh retry, 20/100 packets, cleanup PASS\n";
}
#endif

void loopback_init_exchange(unsigned identity_mode=0)
{
    using namespace std::chrono_literals;
    using P=ReliablePoll;using I=InitInput;using S=UdpSocket::State;
    const InitState::Time start{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"init peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"init bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"init address");
    std::array<char,64> body{};
    UdpCommandDriver<2,2> driver(body);
    expect(driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0,"init open");
    const int fd=driver.fd();
    std::array<std::uint8_t,receive_buffer_limit> raw{};
    std::array<std::uint8_t,normal_outgoing_limit> wire{};
    sockaddr_in client{};socklen_t client_len=sizeof(client);
    InitAlpha wire_alpha{};
    std::array<std::uint8_t,normal_outgoing_limit> step4_wire{};
    std::size_t step4_size=0;
    const auto read_step=[&](std::uint8_t step){
        readable(peer.fd);
        const auto n=recvfrom(peer.fd,raw.data(),raw.size(),0,
            reinterpret_cast<sockaddr*>(&client),&client_len);
        expect(n>0,"init datagram");
        const auto packet=open_init1_packet(Direction::client_to_server,
            std::span{raw}.first(static_cast<std::size_t>(n)));
        expect(packet&&packet->payload.size()>=5&&packet->payload[4]==step,"init step");
        if(step==0&&identity_mode>=6)expect(packet->payload.size()==21&&
            init_detail::get32(packet->payload.data()+5)==1&&
            init_detail::get32(packet->payload.data()+9)<=0x7fffffffu,"owned step0 wire profile");
        if(step==4&&identity_mode){
            expect(static_cast<std::size_t>(n)<=step4_wire.size(),"bounded step4");
            step4_size=static_cast<std::size_t>(n);
            std::copy_n(raw.begin(),step4_size,step4_wire.begin());
            const auto payload=packet->payload.subspan(init_reply_prefix_size);
            ParsedCommandText p{};
            expect(handshake_detail::parse(std::string_view(reinterpret_cast<const char*>(payload.data()),payload.size()),
                "clientinitiv",4,p)&&handshake_detail::decode(handshake_detail::field(p,"alpha"),wire_alpha)==wire_alpha.size(),
                "identity-owned alpha from actual step4");
        }
    };
    const auto reply=[&](std::span<const std::uint8_t> payload){
        const auto n=seal_init1_packet(Direction::server_to_client,
            Header{101,0,Type::init1,static_cast<std::uint8_t>(Flag::unencrypted)},payload,wire);
        expect(n&&sendto(peer.fd,wire.data(),*n,0,reinterpret_cast<sockaddr*>(&client),client_len)==
            static_cast<ssize_t>(*n),"init response");
        readable(fd);
    };
    const bool strict=identity_mode>=6;
    if(strict)expect(!driver.begin_owned_init(driver.attempt()+1,ClientHandshakeMode::legacy,1,start,start+10s)&&
        !driver.begin_owned_init(driver.attempt(),static_cast<ClientHandshakeMode>(99),1,start,start+10s),
        "stale and invalid owned begin rejected");
    if(identity_mode==7&&!modern_key_available()){
        expect(!driver.begin_owned_init(driver.attempt(),ClientHandshakeMode::modern,1,start,start+10s)&&
            driver.fd()<0&&!driver.ready()&&driver.attempt()==0,
            "unavailable modern backend closes before Init1; no downgrade");
        pollfd p{peer.fd,POLLIN,0};expect(poll(&p,1,0)==0,"no negotiation datagram sent");
        return;
    }
    const bool begun=strict?driver.begin_owned_init(driver.attempt(),
        identity_mode==7?ClientHandshakeMode::modern:ClientHandshakeMode::legacy,1,start,start+10s):
        driver.begin_init(1,2,start,start+10s);
    const auto init_attempt=driver.attempt();
    const auto interest=[&](InitState::Time now){
        return strict?driver.init_write_interest(init_attempt,now):driver.init_write_interest(now);
    };
    const auto finish=[&](InitState::Time now){
        return strict?driver.finish_init(init_attempt,now):driver.finish_init(now);
    };
    const auto send=[&](InitState::Time now){
        return strict?driver.poll_init_send(init_attempt,now):driver.poll_init_send(now);
    };
    const auto receive=[&](InitState::Time now){
        return strict?driver.receive_init_one(init_attempt,now,raw):driver.receive_init_one(now,raw);
    };
    const auto advance=[&](InitState::Time now){
        return strict?driver.advance_init(init_attempt,3,now):driver.advance_init(3,now);
    };
    expect(begun&&interest(start)&&
        !finish(start)&&driver.bootstrap_receive(raw).state==S::invalid,
        "exclusive Init1 ownership");
    if(strict)expect(!driver.init_write_interest(start)&&!driver.init_deadline(start)&&
        !driver.init_deadline(init_attempt+1,start)&&
        driver.init_deadline(init_attempt,start)==start+10s&&
        driver.poll_init_send(start+10s)==P::failed&&
        driver.poll_init_send(init_attempt+1,start+10s)==P::failed&&
        !driver.check_init_time(init_attempt+1,start+10s)&&
        !driver.close_bootstrap(init_attempt+1)&&driver.fd()==fd,
        "untagged and stale callbacks cannot send or expire owned exchange");
    if(strict){
        const auto plan=driver.owned_bootstrap_plan(init_attempt,start);
        expect(plan&&plan->phase==UdpOwnedPhase::init1&&!plan->read_interest&&plan->write_interest&&
            plan->deadline==start+10s&&!driver.owned_bootstrap_plan(init_attempt+1,start),
            "initial plan writes only and rejects stale attempt");
    }
    if(strict)expect(receive(start).transport==S::invalid&&driver.fd()==fd,
        "owned receive disabled before actual step0 acceptance");
    if(identity_mode==12){
        using H=OwnedHandshakeStep;
        expect(service_owned_handshake_io(driver,init_attempt+1,start+10s,true,true,raw,raw)==H::stale&&
            service_owned_handshake_io(driver,init_attempt,start,false,false,raw,raw)==H::waiting&&
            service_owned_handshake_io(driver,init_attempt,start,false,true,raw,raw)==H::progress,
            "dispatcher services only captured ready step");
    }else expect(send(start)==P::sent,"step0 sent");
    read_step(0);
    if(strict){
        const auto plan=driver.owned_bootstrap_plan(init_attempt,start);
        expect(plan&&plan->phase==UdpOwnedPhase::init1&&plan->read_interest&&!plan->write_interest&&
            plan->deadline==start+1s,"sent init plan waits for input or retry");
    }
    std::array<std::uint8_t,21> echo{};echo[0]=1;echo.back()=7;reply(echo);
    if(strict)expect(driver.receive_init_one(start+10s,raw).transport==S::invalid&&
        driver.receive_init_one(init_attempt+1,start+10s,raw).transport==S::invalid&&
        driver.fd()==fd,"stale receive leaves echo queued");
    expect(receive(start+1s).protocol==I::accepted,"echo admitted");
    expect(send(start+1s)==P::sent,"step2 sent");read_step(2);
    std::array<std::uint8_t,init_challenge_size> challenge{};
    challenge[0]=3;challenge[64]=3;challenge[128]=17;challenge[132]=3;reply(challenge);
    expect(receive(start+2s).protocol==I::accepted,"challenge admitted");
    if(strict)expect(driver.advance_init(3,start+10s).status==ChallengeStatus::invalid&&
        driver.advance_init(init_attempt+1,3,start+10s).status==ChallengeStatus::invalid&&
        driver.fd()==fd,"stale worker cannot expire or solve current challenge");
    expect(advance(start+2s).status==ChallengeStatus::complete,"puzzle complete");
    if(strict){
        const auto plan=driver.owned_bootstrap_plan(init_attempt,start+2s);
        expect(plan&&plan->phase==UdpOwnedPhase::identity_reply&&!plan->read_interest&&
            !plan->write_interest,"identity work is not socket readiness");
    }
    const std::array<std::uint8_t,3> cmd{'a','b','c'};
    Identity identity;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    if(identity_mode)expect(identity.import_scalar(scalar),"identity fixture");
    if(strict)expect(!driver.prepare_init_reply(cmd,start+2s),"owned init rejects raw step4");
    const bool prepared=identity_mode?driver.prepare_identity_reply(driver.attempt(),identity,start+2s):
        driver.prepare_init_reply(cmd,start+2s);
    expect(prepared&&!finish(start+2s)&&
        send(start+2s)==P::sent,"step4 accepted");read_step(4);
    if(strict){
        const auto plan=driver.owned_bootstrap_plan(init_attempt,start+2s);
        expect(plan&&plan->phase==UdpOwnedPhase::finish_init&&!plan->read_interest&&!plan->write_interest,
            "leave negotiation datagrams queued for finish handoff");
    }
    const std::array<std::uint8_t,1> next{42};
    expect(sendto(peer.fd,next.data(),next.size(),0,reinterpret_cast<sockaddr*>(&client),client_len)==1,
        "queued next-phase input");
    readable(fd);
    if(strict)expect(!driver.finish_init(start+10s)&&!driver.finish_init(init_attempt+1,start+10s)&&
        driver.fd()==fd,"stale or untagged finish cannot expire live transport");
    expect(receive(start+3s).transport==S::invalid&&
        finish(start+3s)&&driver.fd()==fd&&
        !driver.begin_init(1,3,start+3s,start+10s),"handoff preserves socket");
    if(strict){
        const auto plan=driver.owned_bootstrap_plan(init_attempt,start+3s);
        expect(plan&&plan->phase==UdpOwnedPhase::negotiation&&plan->read_interest&&plan->write_interest&&
            plan->deadline==start+10s,"owned negotiation plan with due step4 retry");
        expect(driver.bootstrap_receive(raw).state==S::invalid&&
            driver.receive_owned_bootstrap(driver.attempt()+1,10000,raw).state==S::invalid&&
            driver.receive_owned_bootstrap(driver.attempt(),3000,std::span{raw}.first(1)).state==S::invalid,
            "raw, stale and short receives do not consume pending packet");
        if(identity_mode==8){
            expect(driver.receive_owned_bootstrap(driver.attempt(),10000,raw).state==S::failed&&driver.fd()<0,
                "bootstrap read expiry closes transport");
            return;
        }
        expect(driver.receive_owned_bootstrap(driver.attempt(),3000,raw).size==1&&raw[0]==42,
            "owned attempt receives queued packet");
        if(identity_mode==12){
            expect(driver.poll_owned_init_retry(init_attempt+1,start+10s)==P::failed&&
                driver.poll_owned_init_retry(init_attempt,start+3s)==P::sent&&
                driver.poll_owned_init_retry(init_attempt,start+3s)==P::wait,
                "step4 retry is attempt scoped and rate limited");
            readable(peer.fd);
            const auto n=recv(peer.fd,raw.data(),raw.size(),0);
            expect(n>0&&static_cast<std::size_t>(n)==step4_size&&
                std::equal(raw.begin(),raw.begin()+n,step4_wire.begin()),"exact step4 retry bytes");
            const auto retry_plan=driver.owned_bootstrap_plan(init_attempt,start+3s);
            expect(retry_plan&&retry_plan->read_interest&&!retry_plan->write_interest&&
                retry_plan->deadline==start+4s,"negotiation rearms retry timer");
        }
    }else expect(driver.bootstrap_receive(raw).size==1&&raw[0]==42,"compatibility read");
    if(identity_mode){
        Identity server;
        scalar.back()=2;
        PublicPoint pin{};
        LegacyHandshakeFields fields{};
        expect(server.import_scalar(scalar)&&server.public_point(pin),"legacy server fixture");
        const auto size=server.public_der(fields.omega);
        expect(size.has_value(),"legacy public DER");
        fields.omega_size=*size;fields.alpha=wire_alpha;fields.beta.fill(7);
        const auto attempt=driver.attempt();
        const std::string_view init="clientinit client_nickname=bot";
        const std::array<std::uint8_t,20> shared{};
        expect(driver.bootstrap_send(next).state==S::invalid&&
            !driver.begin_trusted(ClientHandshakeMode::legacy,0,100,wire_alpha,fields.beta,shared,init)&&
            !driver.prepare_pending(attempt,[&](PendingSessionKeys& keys) noexcept {
                return keys.initialize(wire_alpha,fields.beta,shared);
            })&&!driver.prepare_legacy_from_init(attempt+1,identity,pin,fields,3000),
            "identity-owned reply excludes external handoff");
        expect(driver.owned_handshake_deadline(attempt)==10000&&
            !driver.check_owned_handshake(attempt+1,10000)&&driver.fd()==fd,
            "original deadline retained, stale timer isolated");
        if(identity_mode==6||identity_mode==10||identity_mode==11||identity_mode==12){
            using N=UdpNegotiationInput;
            std::array<char,108> omega{};
            const auto omega_size=server.public_base64(omega);
            std::array<unsigned char,17> alpha64{},beta64{};
            expect(omega_size&&EVP_EncodeBlock(alpha64.data(),wire_alpha.data(),10)==16&&
                EVP_EncodeBlock(beta64.data(),fields.beta.data(),10)==16,"wire field fixtures");
            const std::string command=std::string("initivexpand alpha=")+
                reinterpret_cast<const char*>(alpha64.data())+" beta="+
                reinterpret_cast<const char*>(beta64.data())+" omega="+
                std::string(omega.data(),*omega_size);
            std::array<std::uint8_t,receive_buffer_limit> scratch{};
            LegacyHandshakeFields decoded{};
            ModernHandshakeFields other{};
            const auto n=seal_bootstrap_packet(Direction::server_to_client,Header{0,0,Type::command,0},
                {reinterpret_cast<const std::uint8_t*>(command.data()),command.size()},wire);
            expect(n.has_value(),"negotiation wire fixture");
            const std::uint16_t initial_count=identity_mode==12?3:1;
            if(initial_count==1){
                expect(sendto(peer.fd,wire.data(),*n,0,reinterpret_cast<sockaddr*>(&client),client_len)==
                    static_cast<ssize_t>(*n),"single negotiation wire fixture");
            }else{
                const auto fragmented=command+std::string(1,'\0');
                const auto cut=fragmented.size()/3;
                for(const std::uint16_t id:std::array<std::uint16_t,3>{2,0,1}){
                    const auto off=id*cut;
                    const auto length=id==2?fragmented.size()-off:cut;
                    const auto size=seal_bootstrap_packet(Direction::server_to_client,
                        Header{id,0,Type::command,static_cast<std::uint8_t>(id==1?0:static_cast<unsigned>(Flag::fragmented))},
                        {reinterpret_cast<const std::uint8_t*>(fragmented.data()+off),length},wire);
                    expect(size&&sendto(peer.fd,wire.data(),*size,0,reinterpret_cast<sockaddr*>(&client),client_len)==
                        static_cast<ssize_t>(*size),"out-of-order fragment fixture");
                }
            }
            readable(fd);
            expect(driver.receive_owned_negotiation(attempt+1,10000,raw,scratch,decoded)==N::stale&&
                driver.receive_owned_negotiation(attempt,3000,raw,scratch,other)==N::invalid&&
                driver.receive_owned_negotiation(attempt,3000,raw,raw,decoded)==N::invalid,
                "stale mode and alias do not consume candidate");
            if(identity_mode==12){
                for(std::uint16_t i=0;i<initial_count;++i){
                    expect(service_owned_handshake_io(driver,attempt,start+3s,true,false,raw,scratch)==
                        OwnedHandshakeStep::progress&&!driver.ready(),"dispatcher collects owned fragments");
                    if(i+1<initial_count){
                        const auto plan=driver.owned_bootstrap_plan(attempt,start+3s);
                        expect(plan&&plan->phase==UdpOwnedPhase::negotiation,"incomplete candidate cannot activate");
                    }
                }
                expect(driver.poll_owned_init_retry(attempt,start+3s)==P::failed&&driver.fd()==fd,
                    "candidate stops step4 retries");
            }else expect(driver.receive_owned_negotiation(attempt,3000,raw,scratch,decoded)==N::candidate&&
                decoded.alpha==wire_alpha&&decoded.beta==fields.beta&&decoded.omega==fields.omega&&
                !driver.ready(),"decode actual UDP candidate without readiness");
            expect(driver.receive_owned_negotiation(attempt,3000,raw,scratch,decoded)==N::invalid&&
                decoded.omega_size==0,"candidate closes initial receive lane");
            expect(!driver.prepare_owned_negotiation(attempt,3000,identity,pin,0)&&
                !driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&
                !driver.initial_ack_schedule(attempt+1,3000)&&
                driver.poll_initial_ack(attempt+1,10000)==P::failed&&driver.fd()==fd,
                "key prep waits for ACK, stale ACK cannot close");
            const auto ack_plan=driver.owned_bootstrap_plan(attempt,start+3s);
            expect(ack_plan&&ack_plan->phase==UdpOwnedPhase::initial_ack&&ack_plan->write_interest,
                "initial ACK plan requests writable readiness");
            const auto ack_schedule=driver.initial_ack_schedule(attempt,3000);
            expect(ack_schedule&&ack_schedule->write_interest&&ack_schedule->deadline_ms==10000,
                "initial ACK deadline retained");
            if(identity_mode==12)expect(service_owned_handshake_io(driver,attempt,start+3s,false,true,
                raw,scratch)==OwnedHandshakeStep::progress,"dispatcher commits initial ACK");
            else expect(driver.poll_initial_ack(attempt,3000)==P::sent,"initial ACK sent");
            for(std::uint16_t i=1;i<initial_count;++i)
                expect(driver.poll_initial_ack(attempt,3000)==P::sent,"remaining bootstrap ACK");
            expect(driver.poll_initial_ack(attempt,3000)==P::idle,"exact bootstrap ACK count");
            readable(peer.fd);
            const auto ack=recv(peer.fd,raw.data(),raw.size(),0);
            expect(ack>0,"initial ACK wire");
            const auto ack_view=open_bootstrap_packet(Direction::client_to_server,
                std::span{raw}.first(static_cast<std::size_t>(ack)),scratch);
            expect(ack_view&&ack_view->header.type==Type::ack&&ack_view->header.packet_id==0&&
                ack_view->header.client_id==0&&ack_view->size==2&&read_be16(scratch.data())==0,
                "initial ACK uses public bootstrap key and correct counter");
            for(std::uint16_t i=1;i<initial_count;++i){
                readable(peer.fd);
                const auto bytes=recv(peer.fd,raw.data(),raw.size(),0);
                expect(bytes>0,"fragment ACK wire");
                const auto packet=open_bootstrap_packet(Direction::client_to_server,
                    std::span{raw}.first(static_cast<std::size_t>(bytes)),scratch);
                expect(packet&&packet->header.type==Type::ack&&packet->header.packet_id==i&&
                    packet->size==2&&read_be16(scratch.data())==i,"fragment ACK order");
            }
            if(identity_mode==11){
                const auto initial_ack=raw;
                const auto repeat=[&](std::span<const std::uint8_t> packet){
                    expect(sendto(peer.fd,packet.data(),packet.size(),0,
                        reinterpret_cast<sockaddr*>(&client),client_len)==static_cast<ssize_t>(packet.size()),
                        "repeat initial packet");
                    readable(fd);
                };
                auto changed=wire;changed[0]^=1;
                repeat(std::span{changed}.first(*n));
                expect(driver.receive_initial_retry(attempt,3001,raw)==N::ignored&&
                    driver.poll_initial_ack(attempt,3001)==P::idle,"modified packet cannot request retry");
                repeat(std::span{wire}.first(*n));repeat(std::span{wire}.first(*n));
                expect(driver.receive_initial_retry(attempt+1,10000,raw)==N::stale&&
                    driver.receive_initial_retry(attempt,3001,std::span{raw}.first(1))==N::invalid&&
                    driver.receive_initial_retry(attempt,3001,raw)==N::duplicate&&
                    driver.receive_initial_retry(attempt,3001,raw)==N::duplicate,
                    "exact duplicate retry coalesced; invalid calls leave input queued");
                const auto retry=driver.initial_ack_schedule(attempt,3001);
                expect(retry&&!retry->write_interest&&retry->deadline_ms==4000&&
                    driver.poll_initial_ack(attempt,3999)==P::wait&&
                    driver.poll_initial_ack(attempt,4000)==P::sent&&
                    driver.poll_initial_ack(attempt,4000)==P::idle,"rate limited retry");
                readable(peer.fd);
                const auto count=recv(peer.fd,raw.data(),raw.size(),0);
                expect(count==ack&&count>0&&std::equal(raw.begin(),raw.begin()+count,initial_ack.begin()),
                    "retry preserves exact ACK bytes and ID");
                expect(driver.prepare_owned_negotiation(attempt,4000,identity,pin,0)&&
                    driver.activate_prepared(attempt,4000,20000,init)==1,
                    "retransmit does not consume another counter");
                expect(driver.close(1),"retry session close");
                return;
            }
        }
        if(identity_mode==9){
            expect(!driver.prepare_owned_negotiation(attempt,3000,identity,pin,0)&&
                !driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&
                !driver.activate_prepared(attempt,3000,10000,init)&&driver.fd()==fd,
                "owned mode requires an admitted and acknowledged candidate");
        }else if(identity_mode==10){
            fields.beta[0]^=1;
            expect(!driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&driver.fd()<0,
                "substituted beta after ACK closes attempt");
        }else if(identity_mode==7){
            expect(!driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&driver.fd()<0,
                "configured modern profile refuses legacy negotiation and closes");
        }else if(identity_mode==3){
            expect(!driver.prepare_legacy_from_init(attempt,identity,pin,fields,10000)&&driver.fd()<0,
                "key negotiation cannot outlive Init1 deadline");
        }else if(identity_mode==4){
            expect(driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&
                !driver.activate_prepared(attempt,10000,20000,init)&&driver.fd()<0,
                "pending activation cannot extend Init1 deadline");
        }else if(identity_mode==5){
            expect(!driver.check_owned_handshake(attempt,2999)&&driver.fd()<0,
                "post-Init1 clock rollback closes endpoint");
        }else if(identity_mode==2){
            fields.alpha[0]^=1;
            expect(!driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000)&&driver.fd()<0,
                "wrong echoed alpha closes endpoint");
        }else{
            if(strict){
                const auto plan=driver.owned_bootstrap_plan(attempt,start+3s);
                expect(plan&&plan->phase==UdpOwnedPhase::prepare_keys&&!plan->write_interest,
                    "key preparation is owner work");
            }
            bool keys=false;
            if(identity_mode==12){
                using H=OwnedHandshakeStep;
                expect(service_owned_handshake_io(driver,attempt,start+3s,true,true,raw,raw)==H::needs_work&&
                    service_owned_handshake_work(driver,attempt+1,start+10s,identity,pin,0,init,3)==H::stale,
                    "dispatcher separates work from network and rejects stale jobs");
                keys=service_owned_handshake_work(driver,attempt,start+3s,identity,pin,0,init,3)==H::progress;
            }else keys=strict?driver.prepare_owned_negotiation(attempt,3000,identity,pin,0):
                driver.prepare_legacy_from_init(attempt,identity,pin,fields,3000);
            if(strict){
                const auto plan=driver.owned_bootstrap_plan(attempt,start+3s);
                expect(plan&&plan->phase==UdpOwnedPhase::activate,"prepared key activation plan");
            }
            expect(keys,"key preparation succeeded");
            const bool activated=identity_mode==12?
                service_owned_handshake_work(driver,attempt,start+3s,identity,pin,0,init,3)==
                    OwnedHandshakeStep::activated:
                driver.activate_prepared(attempt,3000,20000,init)==1;
            expect(activated&&!driver.ready()&&
                !driver.read_interest(1)&&!driver.owned_bootstrap_plan(attempt,start+3s)&&
                driver.schedule(1,3000)&&driver.schedule(1,3000)->deadline_ms==10000&&
                driver.poll_send(1,3001)==P::sent&&driver.read_interest(1),
                "legacy negotiation uses emitted alpha; reads enabled only after send");
            readable(peer.fd);
            const auto n=recv(peer.fd,raw.data(),raw.size(),0);
            PublicPoint client_point{};SharedSecret secret{};
            CryptoMaterial material;
            expect(n>0&&identity.public_point(client_point)&&server.legacy_shared_secret(client_point,secret)&&
                material.initialize(wire_alpha,fields.beta,secret),"server reference key");
            const auto opened=open_encrypted_packet(material,Direction::client_to_server,0,
                std::span{raw}.first(static_cast<std::size_t>(n)),wire);
            expect(opened&&opened->header.packet_id==1&&opened->header.type==Type::command,
                "clientinit uses reference negotiated key");
            if(identity_mode==6||identity_mode==12){
                std::array<std::uint8_t,receive_buffer_limit> scratch{};
                const std::string_view confirm="initserver aclid=7";
                const auto send_confirm=[&](std::uint16_t id){
                    const auto size=seal_encrypted_packet(material,Direction::server_to_client,
                        Header{id,0,Type::command,0},Sequence{id,0},
                        {reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()},wire);
                    expect(size&&sendto(peer.fd,wire.data(),*size,0,
                        reinterpret_cast<sockaddr*>(&client),client_len)==static_cast<ssize_t>(*size),
                        "encrypted confirmation wire");
                    readable(fd);
                };
                send_confirm(0);
                expect(driver.receive_one(1,3002,raw,scratch)==UdpCommandInput::ignored&&!driver.ready(),
                    "consumed bootstrap command ID cannot confirm");
                const std::uint16_t next=identity_mode==12?3:1;
                send_confirm(next);
                expect(driver.receive_one(1,3003,raw,scratch)==UdpCommandInput::admitted,
                    "session command ID continues after all bootstrap fragments");
                std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
                std::array<std::uint8_t,command_text_limit> text{};
                expect(driver.take(1,3003,Type::command,assembled,text).status==SessionGateOutput::confirmed&&
                    driver.ready()&&driver.poll_send(1,3003)==P::sent,"ordered confirmation and ACK");
                readable(peer.fd);
                const auto ack=recv(peer.fd,raw.data(),raw.size(),0);
                expect(ack>0,"session ACK wire");
                const auto decoded=open_encrypted_packet(material,Direction::client_to_server,0,
                    std::span{raw}.first(static_cast<std::size_t>(ack)),scratch);
                expect(decoded&&decoded->header.type==Type::ack&&decoded->header.packet_id==next&&
                    decoded->header.client_id==7&&decoded->size==2&&read_be16(scratch.data())==next,
                    "encrypted ACK counter continues after all bootstrap ACKs");
            }
            expect(driver.close(1),"legacy identity session close");
        }
    }
    driver.close_bootstrap();
    expect(driver.fd()==-1&&driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0&&
        driver.begin_init(1,4,start,start+1s)&&driver.poll_init_send(start+1s)==P::failed&&
        driver.fd()==-1,"terminal deadline closes bootstrap");
}
void stale_init_after_reopen()
{
    using namespace std::chrono_literals;
    const InitState::Time now{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"reopen peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"reopen bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"reopen address");
    const auto* endpoint=reinterpret_cast<const sockaddr*>(&address);
    std::array<char,64> body{};
    std::array<std::uint8_t,receive_buffer_limit> raw{};
    UdpCommandDriver<2,2> driver(body);
    expect(driver.open(endpoint,len)==0&&driver.begin_owned_init(1,ClientHandshakeMode::legacy,1,now,now+1s)&&
        driver.close_bootstrap(1)&&driver.open(endpoint,len)==0&&
        driver.begin_owned_init(2,ClientHandshakeMode::legacy,2,now,now+2s),"fresh attempt after close");
    expect(!driver.close_bootstrap(1)&&!driver.check_init_time(1,now+2s)&&
        driver.poll_init_send(1,now+2s)==ReliablePoll::failed&&
        driver.receive_init_one(1,now+2s,raw).transport==UdpSocket::State::invalid&&
        driver.advance_init(1,1,now+2s).status==ChallengeStatus::invalid&&
        !driver.finish_init(1,now+2s)&&driver.attempt()==2&&
        driver.init_phase()==InitPhase::waiting_echo,"old attempt events do not touch replacement");
    expect(driver.check_init_time(2,now+1s)&&!driver.check_init_time(2,now+2s)&&driver.fd()<0,
        "current timer closes without socket readiness");
    pollfd p{peer.fd,POLLIN,0};expect(poll(&p,1,0)==0,"timer and stale callbacks send nothing");
}
void owned_connection_lifecycle()
{
    using namespace std::chrono_literals;
    using H=OwnedHandshakeStep;
    const InitState::Time start{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"owner peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"owner bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"owner address");
    const auto* endpoint=reinterpret_cast<const sockaddr*>(&address);
    Identity identity,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(identity.import_scalar(scalar),"owner identity");
    scalar.back()=2;PublicPoint pin{};
    expect(server.import_scalar(scalar)&&server.public_point(pin),"owner independent pin");
    std::array<char,64> body{};
    OwnedConnection<2,2> owner(identity,pin,body);
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    const std::string_view init="clientinit client_nickname=bot";
    expect(!owner.start(endpoint,len,ClientHandshakeMode::legacy,1,start,start+1s,"notclientinit"),
        "owner validates config before opening");
    const auto first=owner.start(endpoint,len,ClientHandshakeMode::legacy,1,start,start+1s,init);
    expect(first==1&&!owner.ready()&&owner.plan(1,start)&&
        owner.plan(1,start)->phase==OwnedConnectionPhase::bootstrap&&
        owner.plan(1,start)->write_interest&&!owner.plan(1,start)->needs_work,
        "owner bootstrap plan");
    expect(owner.service_io(1,start,false,false,raw,scratch).step==H::waiting&&
        owner.service_io(1,start,false,true,raw,scratch).step==H::progress,
        "owner sends only on readiness");
    readable(peer.fd);
    const auto n=recv(peer.fd,raw.data(),raw.size(),0);
    expect(n>0&&open_init1_packet(Direction::client_to_server,
        std::span{raw}.first(static_cast<std::size_t>(n))),"owner actual initial wire");
    expect(owner.service_io(1,start+1s,false,false,raw,scratch).step==H::failed&&
        owner.attempt()==0&&!owner.plan(1,start+1s),"owner independent timeout");
    expect(owner.start(endpoint,len,ClientHandshakeMode::legacy,2,start+1s,start+2s,init)==2&&
        owner.service_io(1,start+2s,true,true,raw,scratch).step==H::stale&&
        !owner.stop(1)&&owner.attempt()==2,"owner isolates replacement attempt");
    std::stop_source cancellation;cancellation.request_stop();
    expect(owner.service_work(2,start+1s,0,3,cancellation.get_token())==H::failed&&
        owner.attempt()==0,"cancel current owner attempt");
}
void owned_connection_confirmation([[maybe_unused]] const char* ffmpeg)
{
    using namespace std::chrono_literals;
    using H=OwnedHandshakeStep;using I=UdpCommandInput;
    const InitState::Time start{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"confirmation peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"confirmation bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"confirmation address");
    Identity identity,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(identity.import_scalar(scalar),"confirmation identity");
    scalar.back()=2;PublicPoint pin{},client_point{};
    expect(server.import_scalar(scalar)&&server.public_point(pin)&&identity.public_point(client_point),
        "confirmation independent peer pin");
    std::array<char,64> body{};
    OwnedConnection<2,2> owner(identity,pin,body);
    std::string init="clientinit client_nickname=bot";
    ReconnectConfig reconnect_config;
    OwnedReconnect<2,2> reconnect(owner,reconnect_config);
    ConnectionPollSet<1,2,2> poll_set;
    const auto handle=poll_set.attach(reconnect);
    expect(handle.has_value(),"confirmation poll registration");
    const ReconnectLaunch launch{reinterpret_cast<const sockaddr*>(&address),len,
        ClientHandshakeMode::legacy,1,start+10s,init};
    expect(reconnect.start(start,launch)&&reconnect.transport_attempt()==1,"confirmation start");
    init.assign("clientinit client_nickname=changed");
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,normal_outgoing_limit> wire{};
    sockaddr_in client{};socklen_t client_len=sizeof(client);
    const auto receive_peer=[&](){
        readable(peer.fd);
        const auto n=recvfrom(peer.fd,raw.data(),raw.size(),0,
            reinterpret_cast<sockaddr*>(&client),&client_len);
        expect(n>0,"owner peer receives");
        return std::span{raw}.first(static_cast<std::size_t>(n));
    };
    const auto send_peer=[&](std::span<const std::uint8_t> bytes){
        expect(sendto(peer.fd,bytes.data(),bytes.size(),0,
            reinterpret_cast<sockaddr*>(&client),client_len)==static_cast<ssize_t>(bytes.size()),
            "owner peer sends");
        const auto plan=owner.plan(1,start+2s);
        expect(plan.has_value(),"owner endpoint still planned");readable(plan->fd);
    };
    const auto init_reply=[&](std::span<const std::uint8_t> payload){
        const auto n=seal_init1_packet(Direction::server_to_client,
            Header{101,0,Type::init1,static_cast<std::uint8_t>(Flag::unencrypted)},payload,wire);
        expect(n.has_value(),"owner init wire");send_peer(std::span{wire}.first(*n));
    };
    const auto io=[&](InitState::Time now,bool read,bool write){
        return owner.service_io(1,now,read,write,raw,scratch).step;
    };
    std::optional<ConnectionPollSet<1,2,2>::WorkLease> old_lease;
    const auto work=[&](InitState::Time now){
        const auto round=poll_set.wait(now,0);
        expect(!round.error&&round.count==1&&
            poll_set.dispatch_one(round.items[0],now,raw,scratch).kind==ConnectionDispatchKind::work,
            "confirmation work requested");
        const auto lease=poll_set.acquire_work(round.items[0],now);
        expect(lease.has_value()&&!poll_set.current(round.items[0],now)&&
            !poll_set.acquire_work(round.items[0],now)&&!poll_set.detach(*handle),
            "confirmation exclusive work lease");
        expect(poll_set.dispatch_one(round.items[0],now,raw,scratch).kind==ConnectionDispatchKind::stale&&
            poll_set.wait(now,0).count==0,"confirmation leased bot not polled or dispatched");
        if(old_lease)expect(!poll_set.release_work(*old_lease),"confirmation stale lease rejected");
        const auto result=lease->run(now,0,3);
        expect(poll_set.release_work(*lease)&&!poll_set.release_work(*lease),
            "confirmation one-shot lease return");
        old_lease=lease;return result;
    };
    expect(io(start,false,true)==H::progress,"owner step0");
    auto packet=open_init1_packet(Direction::client_to_server,receive_peer());
    expect(packet&&packet->payload.size()>=5&&packet->payload[4]==0,"owner step0 wire");
    std::array<std::uint8_t,21> echo{};echo[0]=1;echo.back()=7;init_reply(echo);
    expect(io(start+1s,true,false)==H::progress&&io(start+1s,false,true)==H::progress,"owner step2");
    packet=open_init1_packet(Direction::client_to_server,receive_peer());
    expect(packet&&packet->payload.size()>=5&&packet->payload[4]==2,"owner step2 wire");
    std::array<std::uint8_t,init_challenge_size> challenge{};
    challenge[0]=3;challenge[64]=3;challenge[128]=17;challenge[132]=3;init_reply(challenge);
    expect(io(start+2s,true,false)==H::progress&&owner.plan(1,start+2s)->needs_work&&
        io(start+2s,true,true)==H::needs_work&&work(start+2s)==H::progress&&
        work(start+2s)==H::progress&&io(start+2s,false,true)==H::progress,"owner solve and identity");
    packet=open_init1_packet(Direction::client_to_server,receive_peer());
    expect(packet&&packet->payload.size()>init_reply_prefix_size&&packet->payload[4]==4,"owner step4 wire");
    const auto command=packet->payload.subspan(init_reply_prefix_size);
    ParsedCommandText parsed{};InitAlpha alpha{},beta{};beta.fill(7);
    expect(handshake_detail::parse(std::string_view(reinterpret_cast<const char*>(command.data()),command.size()),
        "clientinitiv",4,parsed)&&handshake_detail::decode(handshake_detail::field(parsed,"alpha"),alpha)==alpha.size(),
        "owner actual alpha");
    // Simulate saturated admission before handing work to the queue.
    // The pending work remains visible, but cannot force a zero-time poll.
    const auto wait_begin=InitState::Clock::now();
    const auto saturated=poll_set.wait(start+2s,20,-1,false);
    expect(!saturated.error&&saturated.count==1&&saturated.items[0].plan.transport&&
        saturated.items[0].plan.transport->needs_work&&saturated.items[0].revents==0&&
        InitState::Clock::now()-wait_begin>=10ms,"saturated work does not spin poll");
    using Queue=ConnectionWorkQueue<1,1,1,2,2>;
    Queue::ClockSample sample{start+2s,0};
    Queue queue(poll_set,[](void* context) noexcept {
        return *static_cast<const Queue::ClockSample*>(context);
    },&sample);
    const auto async_work=[&](){
        const auto round=queue.wait(start+2s,0);
        expect(!round.error&&round.count==1&&queue.can_submit(),"worker admission round");
        using A=Queue::WorkAdmission;
        using K=ConnectionDispatchKind;
        const auto invalid=queue.dispatch_one(round.items[0],start+2s,0,raw,scratch);
        expect(invalid.connection.kind==K::work&&invalid.admission==A::invalid_budget&&
            !invalid.connection.io&&queue.can_submit()&&queue.outstanding()==0&&
            poll_set.current(round.items[0],start+2s),"invalid work budget retains ownership");
        const auto admitted=queue.dispatch_one(round.items[0],start+2s,3,raw,scratch);
        expect(admitted.connection.kind==K::work&&admitted.admission==A::submitted&&
            !admitted.connection.io&&queue.outstanding()==1&&
            !queue.can_submit()&&!queue.submit(round.items[0],start+2s,3)&&
            !poll_set.detach(*handle),"worker exclusive admission and backpressure");
        const auto stale=queue.dispatch_one(round.items[0],start+2s,3,raw,scratch);
        expect(stale.connection.kind==K::stale&&stale.admission==A::not_requested&&
            queue.outstanding()==1,"leased snapshot cannot dispatch or admit again");
        const auto waiting=queue.wait(start+2s,1000);
        expect(!waiting.error&&waiting.count==0&&(waiting.worker_events&POLLIN)&&!waiting.control_events,
            "leased bot omitted and completion wakes poll");
        std::array<std::uint8_t,16> leased_assembled{},leased_text{};
        std::array<char,64> leased_request{};
        expect(poll_set.take(*handle,1,1,start+2s,Type::command,leased_assembled,leased_text).status==
            SessionGateOutput::invalid&&poll_set.request(*handle,1,1,start+2s,"whoami",{},42,5000,
            leased_request).status==TrackedSendStatus::not_ready&&
            !poll_set.recover(*handle,1)&&!poll_set.confirm(*handle,1,start+2s)&&
            !poll_set.stop(*handle,1)&&!poll_set.fail(*handle,1,ReconnectReason::timeout,start+2s),
            "leased application and lifecycle operations refused");
        const auto completed=queue.collect();
        expect(completed.wake_ok&&completed.count==1&&completed.items[0].released&&
            completed.items[0].handle==*handle&&completed.items[0].epoch==1&&completed.items[0].attempt==1&&
            completed.items[0].state==mssv::WorkerCompletionState::finished&&completed.items[0].step&&
            queue.outstanding()==0&&queue.collect().count==0,"collect and return ownership");
        return *completed.items[0].step;
    };
    expect(async_work()==H::progress,"owner finish Init1 via worker");
    std::array<char,108> omega{};
    std::array<unsigned char,17> a64{},b64{};
    const auto omega_size=server.public_base64(omega);
    expect(omega_size&&EVP_EncodeBlock(a64.data(),alpha.data(),10)==16&&
        EVP_EncodeBlock(b64.data(),beta.data(),10)==16,"owner negotiation fixture");
    const std::string negotiation=std::string("initivexpand alpha=")+
        reinterpret_cast<const char*>(a64.data())+" beta="+reinterpret_cast<const char*>(b64.data())+
        " omega="+std::string(omega.data(),*omega_size);
    auto n=seal_bootstrap_packet(Direction::server_to_client,Header{0,0,Type::command,0},
        {reinterpret_cast<const std::uint8_t*>(negotiation.data()),negotiation.size()},wire);
    expect(n.has_value(),"owner candidate wire");send_peer(std::span{wire}.first(*n));
    expect(io(start+2s,true,false)==H::progress&&io(start+2s,false,true)==H::progress,"owner negotiation ACK");
    const auto ack=open_bootstrap_packet(Direction::client_to_server,receive_peer(),scratch);
    expect(ack&&ack->header.type==Type::ack&&ack->header.packet_id==0&&ack->size==2&&
        read_be16(scratch.data())==0,"owner initial ACK");
    expect(async_work()==H::progress&&async_work()==H::activated&&
        owner.plan(1,start+2s)->phase==OwnedConnectionPhase::confirming&&!owner.ready()&&
        !owner.plan(1,start+2s)->read_interest,"owner activated but not confirmed");
    expect(io(start+2s,false,true)==H::progress,"owner clientinit");
    SharedSecret secret{};CryptoMaterial material;
    expect(server.legacy_shared_secret(client_point,secret)&&material.initialize(alpha,beta,secret),
        "owner independent negotiated material");
    const auto clientinit_wire=receive_peer();
    const auto clientinit_size=clientinit_wire.size();
    std::array<std::uint8_t,normal_outgoing_limit> original_clientinit{};
    expect(clientinit_size<=original_clientinit.size(),"owner clientinit wire bound");
    std::copy(clientinit_wire.begin(),clientinit_wire.end(),original_clientinit.begin());
    const auto clientinit=open_encrypted_packet(material,Direction::client_to_server,0,clientinit_wire,scratch);
    expect(clientinit&&clientinit->header.packet_id==1&&
        std::string_view(reinterpret_cast<const char*>(scratch.data()),clientinit->size)=="clientinit client_nickname=bot",
        "owner retained original clientinit copy");
    const std::string_view confirm="initserver aclid=7";
    n=seal_encrypted_packet(material,Direction::server_to_client,Header{1,0,Type::command,0},Sequence{1,0},
        {reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()},wire);
    expect(n.has_value(),"owner confirmation wire");send_peer(std::span{wire}.first(*n));
    const auto before_retry=start+3s-1ms;
    const auto received=owner.service_io(1,before_retry,true,false,raw,scratch);
    expect(received.step==H::progress&&received.input==I::admitted&&!owner.ready(),"owner queued confirmation");
    sample.steady=before_retry;
    const auto iteration=queue.run_once(100,3,raw,scratch);
    const auto& command_round=iteration.polled;
    expect(!iteration.error&&iteration.count==1&&iteration.completed.count==0&&
        !command_round.error&&command_round.count==1&&
        command_round.items[0].plan.transport&&command_round.items[0].plan.transport->normal_command&&
        !command_round.items[0].plan.transport->low_command,"ordered confirmation wakes owner");
    const auto& dispatch=iteration.dispatched[0];
    expect(dispatch.connection.kind==ConnectionDispatchKind::command&&
        dispatch.connection.normal_command&&!dispatch.connection.low_command&&
        !dispatch.connection.io&&dispatch.admission==Queue::WorkAdmission::not_requested,
        "queued command dispatched without new socket receive");
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    expect(poll_set.take(*handle,2,1,start+3s,Type::command,assembled,text).status==SessionGateOutput::invalid&&
        poll_set.take(*handle,1,2,start+3s,Type::command,assembled,text).status==SessionGateOutput::invalid&&
        !owner.ready(),"stale application identities cannot consume confirmation");
    struct SeenCommands {std::size_t confirmed=0,normal=0,low=0;bool valid=true;};
    SeenCommands seen{};
    const auto sink=[](void* context,Type lane,const CommandSessionMessage& m,std::string_view wire) noexcept {
        auto& seen=*static_cast<SeenCommands*>(context);
        if(m.status==SessionGateOutput::confirmed){
            ++seen.confirmed;seen.valid=seen.valid&&lane==Type::command&&wire=="initserver aclid=7";
        }else if(m.status==SessionGateOutput::application){
            if(lane==Type::command){++seen.normal;seen.valid=seen.valid&&wire=="notifycliententerview clid=8";}
            else{++seen.low;seen.valid=seen.valid&&wire=="notifyclientleftview clid=8";}
        }else seen.valid=false;
        return true;
    };
    using D=Queue::DrainStatus;
    // The earlier stale identity calls did not advance either clock.
    expect(queue.drain_commands(command_round.items[0],0,assembled,text,sink,&seen).status==D::invalid&&
        queue.drain_commands(command_round.items[0],1,assembled,assembled,sink,&seen).status==D::invalid&&
        !owner.ready()&&seen.confirmed==0,"invalid command drain leaves confirmation queued");
    auto stale_item=command_round.items[0];++stale_item.plan.epoch;
    expect(queue.drain_commands(stale_item,1,assembled,text,sink,&seen).status==D::stale&&
        !owner.ready(),"stale drain leaves confirmation queued");
    const auto drained=queue.drain_commands(command_round.items[0],2,assembled,text,sink,&seen);
    expect(drained.status==D::confirmed&&drained.count==1&&seen.confirmed==1&&seen.valid&&
        owner.ready()&&owner.plan(1,start+3s)->phase==OwnedConnectionPhase::connected&&
        !owner.plan(1,start+3s)->normal_command,
        "owner confirms only after authenticated ordered initserver");
    // The peer has not ACKed clientinit. At exactly +1000 ms the
    // reliable sender must retry its original ciphertext before the new ACK.
    expect(io(start+3s,false,true)==H::progress,"owner due clientinit retry");
    const auto retry_wire=receive_peer();
    expect(retry_wire.size()==clientinit_size&&
        std::equal(retry_wire.begin(),retry_wire.end(),original_clientinit.begin()),
        "owner exact clientinit retry before confirmation ACK");
    expect(io(start+3s,false,true)==H::progress,"owner confirmation ACK");
    const auto encrypted_ack=open_encrypted_packet(material,Direction::client_to_server,0,receive_peer(),scratch);
    expect(encrypted_ack&&encrypted_ack->header.type==Type::ack&&encrypted_ack->header.packet_id==1&&
        read_be16(scratch.data())==1,"owner ACK counter handoff");
    std::array<char,normal_outgoing_limit> command_buffer{};
    const std::array<std::uint8_t,3> audio{0xaa,0xbb,0xcc};
    using V=VoiceStageStatus;
    expect(poll_set.stage_voice(*handle,1,1,start+3s,VoiceCodec::opus_music,audio)==V::not_ready,
        "voice waits for owner lifecycle confirmation");
#ifdef MSSV_TEST_OWNED_FFMPEG
    auto receive_owner=std::make_shared<NativeVoiceReceiveOwner>(50,4);
    auto receive_observer=std::make_shared<NativeVoiceTransportObserver>(receive_owner);
    expect(!reconnect.attach_authenticated_voice(1,1,start+3s,receive_observer),
        "voice observer waits for logical confirmation");
#endif
    expect(poll_set.request(*handle,1,1,start+3s,"whoami",{},42,5000,command_buffer).status==
        TrackedSendStatus::not_ready&&!poll_set.confirm(*handle,2,start+3s)&&
        poll_set.confirm(*handle,1,start+3s),"confirmation lifecycle gates application requests");
    expect(poll_set.request(*handle,1,2,start+3s,"whoami",{},42,5000,command_buffer).status==
        TrackedSendStatus::not_ready,"stale application request refused");
    // Authenticated normal and low lanes can both contain queued records.
    const auto notification=[&](Type lane,std::uint16_t id,std::string_view value){
        const auto size=seal_encrypted_packet(material,Direction::server_to_client,Header{id,0,lane,0},Sequence{id,0},
            {reinterpret_cast<const std::uint8_t*>(value.data()),value.size()},wire);
        expect(size.has_value(),"notification wire");send_peer(std::span{wire}.first(*size));
        expect(owner.service_io(1,start+3s,true,false,raw,scratch).input==I::admitted,"notification admitted");
    };
    notification(Type::command,2,"notifycliententerview clid=8");
    notification(Type::command_low,0,"notifyclientleftview clid=8");
    sample.steady=start+3s;
    const auto ready_round=queue.run_once(0,3,raw,scratch);
    expect(!ready_round.error&&ready_round.count==1&&
        ready_round.dispatched[0].connection.kind==ConnectionDispatchKind::command&&
        ready_round.dispatched[0].connection.normal_command&&ready_round.dispatched[0].connection.low_command,
        "both authenticated lanes are ready");
    const auto first_drain=queue.drain_commands(ready_round.polled.items[0],1,assembled,text,sink,&seen);
    expect(first_drain.status==D::budget_exhausted&&first_drain.count==1&&
        seen.normal==1&&seen.low==0&&seen.valid,"bounded normal drain");
    const auto second_drain=queue.drain_commands(ready_round.polled.items[0],2,assembled,text,sink,&seen);
    expect(second_drain.status==D::idle&&second_drain.count==1&&
        seen.normal==1&&seen.low==1&&seen.valid,"low drain and no duplicate delivery");
    // Both authenticated notifications require ACKs. Drain these before
    // trying to stage another application request or voice packet.
    expect(poll_set.request(*handle,1,1,start+3s,"whoami",{},42,5000,command_buffer).status==
        TrackedSendStatus::busy&&
        poll_set.stage_voice(*handle,1,1,start+3s,VoiceCodec::opus_music,audio)==V::busy,
        "queued ACKs retain priority");
    // Exercise the playback reactor's held-packet contract against
    // the real confirmed session, not a mock transport.
    struct AudioFixture {
        using Packet=mssv::NativePlaybackSession::Packet;
        using Step=mssv::NativePlaybackSession::Step;
        using Action=mssv::NativePlaybackSession::Action;
        unsigned ticks=0;
        void pause() noexcept {}
        void resume() noexcept {}
        Step tick(std::uint64_t now,Packet& packet) noexcept
        {
            Step step{};
            if(ticks++){step.action=Action::completed;return step;}
            packet.size=3;packet.bytes[0]=0xaa;packet.bytes[1]=0xbb;packet.bytes[2]=0xcc;
            step.action=Action::packet;step.deadline_ns=now+20'000'000;return step;
        }
    } player;
    using AudioSink=PlaybackVoiceSink<Queue::PollSet>;
    using AudioReactor=mssv::PlaybackReactor<AudioFixture,1>;
    AudioSink audio_sink(poll_set,*handle,1,1,VoiceCodec::opus_music,
        [](void* context) noexcept {return *static_cast<InitState::Time*>(context);},&sample.steady);
    AudioReactor audio_reactor;
    const auto audio_token=audio_reactor.attach(player,audio_sink);
    constexpr std::uint64_t audio_now=3'000'000'000;
    expect(audio_token&&audio_reactor.run_ready(audio_now)&&
        audio_reactor.interest(*audio_token)->state==AudioReactor::State::blocked&&
        audio_reactor.interest(*audio_token)->write_fd==-1&&player.ticks==1,
        "playback holds audio behind queued ACKs without polling UDP writability");
    expect(audio_reactor.run_ready(audio_now)&&player.ticks==1,
        "blocked playback does not decode another packet");
    expect(io(start+3s,false,true)==H::progress,"normal notification ACK");
    const auto normal_ack=open_encrypted_packet(material,Direction::client_to_server,0,receive_peer(),scratch);
    expect(normal_ack&&normal_ack->header.type==Type::ack&&normal_ack->header.packet_id==2&&
        normal_ack->size==2&&read_be16(scratch.data())==2,"normal notification ACK wire");
    expect(audio_reactor.notify_writable(*audio_token,-1)&&audio_reactor.run_ready(audio_now)&&
        audio_reactor.interest(*audio_token)->state==AudioReactor::State::blocked&&player.ticks==1,
        "first ACK progress cannot bypass the second queued ACK");
    expect(io(start+3s,false,true)==H::progress,"low notification ACK");
    const auto low_ack=open_plain_packet(material,Direction::client_to_server,receive_peer());
    expect(low_ack&&low_ack->header.type==Type::ack_low&&low_ack->payload.size()==2&&
        read_be16(low_ack->payload.data())==0,"low notification ACK wire");
#ifdef MSSV_TEST_OWNED_FFMPEG
    // Exercise the concrete opt-in receive adapter on the independently
    // authenticated loopback session, with actual Opus and no recording.
    expect(!reconnect.attach_authenticated_voice(2,1,start+3s,receive_observer)&&
        !reconnect.attach_authenticated_voice(1,2,start+3s,receive_observer)&&
        reconnect.attach_authenticated_voice(1,1,start+3s,receive_observer)&&
        !reconnect.attach_authenticated_voice(1,1,start+3s,receive_observer),
        "only current confirmed identities attach one observer");
    int encode_error=OPUS_OK;
    std::unique_ptr<OpusEncoder,decltype(&opus_encoder_destroy)> receive_encoder(
        opus_encoder_create(48000,2,OPUS_APPLICATION_AUDIO,&encode_error),opus_encoder_destroy);
    expect(receive_encoder&&encode_error==OPUS_OK,"observer Opus encoder");
    std::array<opus_int16,1920> receive_pcm{};
    std::array<std::uint8_t,1275+5> receive_payload{};
    receive_payload[1]=99; // Inner ID deliberately differs from outer sequence.
    receive_payload[3]=8;receive_payload[4]=5;
    const auto encoded=opus_encode(receive_encoder.get(),receive_pcm.data(),960,
        receive_payload.data()+5,1275);
    expect(encoded>0,"observer synthetic Opus packet");
    const auto receive_audio=[&](std::uint16_t outer){
        const auto size=seal_encrypted_packet(material,Direction::server_to_client,
            Header{outer,0,Type::voice,0},Sequence{outer,0},
            std::span{receive_payload}.first(5+static_cast<std::size_t>(encoded)),wire);
        expect(size.has_value(),"observer encrypted packet");
        send_peer(std::span{wire}.first(*size));
        return owner.service_io(1,start+3s,true,false,raw,scratch).input;
    };
    expect(receive_audio(1)==I::voice&&receive_owner->count(1).size==0,
        "authenticated unknown sender allocates no decoder");
    expect(!receive_observer->add_sender(2,8,3000)&&receive_observer->add_sender(1,8,3000),
        "consent is explicit and attempt scoped");
    expect(receive_audio(1)==I::ignored&&receive_owner->count(1).size==0,
        "old packet cannot be replayed after consent");
    expect(receive_audio(2)==I::voice&&receive_owner->count(1).size==1,
        "fresh authenticated packet reaches native decoder");
    expect(!receive_observer->sender_left(2,8)&&receive_observer->sender_left(1,8)&&
        receive_owner->count(1).size==0,"sender retirement clears codec");
    std::array<std::uint8_t,3840> observer_pcm{};
    expect(receive_owner->pull(1,observer_pcm).size==0,"sender retirement clears PCM");
    expect(!reconnect.detach_authenticated_voice(2,1)&&!reconnect.detach_authenticated_voice(1,2)&&
        reconnect.detach_authenticated_voice(1,1)&&!reconnect.detach_authenticated_voice(1,1)&&
        receive_owner->count(1).status==MSSV_VOICE_MIX_STALE&&
        !receive_observer->add_sender(1,8,3000),"detach retires receive owner exactly once");
    // Install a new explicitly authorized owner for this same transport.
    auto replacement_receive_owner=std::make_shared<NativeVoiceReceiveOwner>(50,4);
    auto replacement_receive_observer=std::make_shared<NativeVoiceTransportObserver>(replacement_receive_owner);
    expect(reconnect.attach_authenticated_voice(1,1,start+3s,replacement_receive_observer)&&
        replacement_receive_observer->add_sender(1,8,3000)&&
        receive_audio(3)==I::voice&&replacement_receive_owner->count(1).size==1,
        "fresh observer receives only after explicit attachment and consent");
#endif
    expect(poll_set.stage_voice(*handle,2,1,start+3s,VoiceCodec::opus_music,audio)==V::not_ready&&
        poll_set.stage_voice(*handle,1,2,start+3s,VoiceCodec::opus_music,audio)==V::not_ready&&
        poll_set.stage_voice(*handle,1,1,start+3s,static_cast<VoiceCodec>(127),audio)==V::rejected,
        "voice rejects stale identities and invalid codec");
    expect(audio_reactor.notify_writable(*audio_token,-1)&&audio_reactor.run_ready(audio_now)&&
        audio_reactor.interest(*audio_token)->state==AudioReactor::State::active&&player.ticks==1&&
        poll_set.stage_voice(*handle,1,1,start+3s,VoiceCodec::opus_music,audio)==V::busy,
        "playback transfers exactly one held packet into the sole pending slot");
    expect(audio_reactor.run_ready(audio_now+1)&&player.ticks==1,
        "no catch-up packet after delayed acceptance");
    expect(io(start+3s,false,true)==H::progress,"voice datagram sent");
    const auto voice=open_plain_packet(material,Direction::client_to_server,receive_peer());
    expect(voice&&voice->header.type==Type::voice&&voice->header.packet_id==0&&
        voice->header.client_id==7&&voice->payload.size()==audio.size()+3&&
        read_be16(voice->payload.data())==0&&voice->payload[2]==5&&
        std::equal(audio.begin(),audio.end(),voice->payload.begin()+3),"voice wire through owned connection");
    expect(audio_reactor.run_ready(audio_now+20'000'000)&&
        audio_reactor.outcome(*audio_token)->state==AudioReactor::State::completed&&
        audio_reactor.detach(*audio_token),"playback completes and detaches");
    // Whisper shares the confirmed owner/ACK/pending-slot gate, but has
    // an independent wire sequence and explicit target format.
    std::array<std::uint64_t,1> channels{0x0102030405060708ULL};
    std::array<std::uint16_t,1> clients{0x1234};
    const auto now=sample.steady;
    expect(poll_set.stage_whisper(*handle,2,1,now,VoiceCodec::opus_music,channels,clients,audio)==V::not_ready&&
        poll_set.stage_whisper(*handle,1,2,now,VoiceCodec::opus_music,channels,clients,audio)==V::not_ready&&
        poll_set.stage_whisper(*handle,1,1,now,VoiceCodec::opus_music,{},{},audio)==V::rejected,
        "whisper refuses stale identity and empty destinations");
    const std::array<std::uint16_t,256> too_many_clients{};
    expect(!WhisperDestination::copy({}, {})&&!WhisperDestination::copy({},too_many_clients),
        "whisper binding rejects empty and overflowing target lists");
    auto destination=WhisperDestination::copy(channels,clients);
    expect(destination.has_value(),"whisper binding owns its target lists");
    channels[0]=99;
    clients[0]=98;
    const auto voice_clock=[](void* context) noexcept {return *static_cast<InitState::Time*>(context);};
    PlaybackVoiceSink<Queue::PollSet,WhisperDestination> whisper_sink(poll_set,*handle,1,1,
        VoiceCodec::opus_music,std::move(*destination),voice_clock,&sample.steady);
    PlaybackVoiceSink<Queue::PollSet,GroupWhisperDestination> group_sink(poll_set,*handle,1,1,
        VoiceCodec::opus_music,{WhisperGroupType::server_group,WhisperGroupTarget::current_channel,9},
        voice_clock,&sample.steady);
    expect(whisper_sink.send(audio)==AudioSink::Result::accepted&&
        poll_set.stage_voice(*handle,1,1,now,VoiceCodec::opus_music,audio)==V::busy,
        "targeted whisper shares single pending slot");
    AudioFixture group_player;
    AudioReactor group_reactor;
    const auto group_token=group_reactor.attach(group_player,group_sink);
    expect(group_token&&group_reactor.run_ready(audio_now)&&
        group_reactor.interest(*group_token)->state==AudioReactor::State::blocked&&
        group_reactor.interest(*group_token)->write_fd==-1&&group_player.ticks==1,
        "group playback retains audio behind targeted whisper");
    const auto sent_round=queue.run_once(0,3,raw,scratch);
    expect(!sent_round.error&&sent_round.count==1,"targeted whisper owner iteration");
    const auto& sent_item=sent_round.polled.items[0];
    const auto& sent_dispatch=sent_round.dispatched[0].connection;
    expect(sent_dispatch.kind==ConnectionDispatchKind::io&&sent_dispatch.io&&
        sent_dispatch.io->datagram_sent&&sent_dispatch.io->transmitted_header&&
        sent_dispatch.io->transmitted_header->type==Type::voice_whisper&&
        sent_dispatch.io->transmitted_header->packet_id==0,
        "targeted whisper exact kernel send receipt");
    const auto targeted=open_plain_packet(material,Direction::client_to_server,receive_peer());
    const std::array<std::uint8_t,18> targeted_bytes{0,0,5,1,1,1,2,3,4,5,6,7,8,0x12,0x34,0xaa,0xbb,0xcc};
    expect(targeted&&targeted->header.type==Type::voice_whisper&&targeted->header.packet_id==0&&
        targeted->header.client_id==7&&!targeted->header.has(Flag::new_protocol)&&
        targeted->payload.size()==targeted_bytes.size()&&
        std::equal(targeted_bytes.begin(),targeted_bytes.end(),targeted->payload.begin()),
        "targeted whisper exact wire");
    auto stale_send_item=sent_item;
    ++stale_send_item.handle.generation;
    auto no_send=sent_dispatch;
    no_send.io->datagram_sent=false;
    expect(!group_sink.notify_after_send(group_reactor,*group_token,stale_send_item,sent_dispatch)&&
        !group_sink.notify_after_send(group_reactor,*group_token,sent_item,no_send)&&
        !whisper_sink.notify_after_send(group_reactor,*group_token,sent_item,sent_dispatch)&&
        !group_reactor.interest(*group_token)->immediate,
        "no playback wake for stale connection, unrelated progress or wrong sink");
    stale_send_item=sent_item;
    ++stale_send_item.plan.transport->attempt;
    expect(!group_sink.notify_after_send(group_reactor,*group_token,stale_send_item,sent_dispatch),
        "no playback wake across transport attempts");
    expect(group_sink.notify_after_send(group_reactor,*group_token,sent_item,sent_dispatch)&&
        group_reactor.run_ready(audio_now)&&
        group_reactor.interest(*group_token)->state==AudioReactor::State::active&&group_player.ticks==1,
        "group playback retries the held audio after targeted whisper send");
    expect(io(now,false,true)==H::progress,"group whisper sent");
    const auto grouped=open_plain_packet(material,Direction::client_to_server,receive_peer());
    const std::array<std::uint8_t,16> grouped_bytes{0,1,5,0,1,0,0,0,0,0,0,0,9,0xaa,0xbb,0xcc};
    expect(grouped&&grouped->header.type==Type::voice_whisper&&grouped->header.packet_id==1&&
        grouped->header.client_id==7&&grouped->header.has(Flag::new_protocol)&&
        grouped->payload.size()==grouped_bytes.size()&&
        std::equal(grouped_bytes.begin(),grouped_bytes.end(),grouped->payload.begin()),
        "group whisper exact wire");
    expect(group_reactor.detach(*group_token),"group playback detaches");
#ifdef MSSV_TEST_OWNED_FFMPEG
    if(ffmpeg){
        // Acknowledge the original reliable clientinit before advancing
        // real media time, so retransmissions cannot masquerade as audio.
        const auto clientinit_ack=encode_ack(1);
        const auto ack_size=seal_encrypted_packet(material,Direction::server_to_client,
            Header{0,0,Type::ack,0},Sequence{0,0},clientinit_ack,wire);
        expect(ack_size.has_value(),"media clientinit ACK fixture");
        send_peer(std::span{wire}.first(*ack_size));
        expect(owner.service_io(1,start+3s,true,false,raw,scratch).input==I::admitted,
            "media clientinit ACK admitted");
        const auto run_media=[&](auto& media_sink,Type type,bool group,
            std::uint16_t first_id,std::span<const std::uint8_t> destination_prefix){
            mssv::NativePlaybackSession media(2,64000);
            const char* args[]={"-hide_banner","-nostdin","-loglevel","error",
                "-filter_threads","1","-threads","1","-f","lavfi","-i",
                "sine=frequency=440:sample_rate=48000:duration=0.4",
                "-ac","2","-ar","48000","-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"};
            expect(media.start(ffmpeg,args,static_cast<std::uint32_t>(std::size(args))).status==
                MSSV_SESSION_STARTED,"owned real FFmpeg starts");
            using MediaReactor=mssv::PlaybackReactor<mssv::NativePlaybackSession,1>;
            MediaReactor media_reactor;
            RuntimePoll<Queue,MediaReactor> runtime;
            const auto token=media_reactor.attach(media,media_sink);
            expect(token.has_value(),"owned real media attached");
            int error=OPUS_OK;
            std::unique_ptr<OpusDecoder,decltype(&opus_decoder_destroy)> decoder(
                opus_decoder_create(48000,2,&error),opus_decoder_destroy);
            expect(decoder&&error==OPUS_OK,"independent Opus decoder");
            std::array<opus_int16,1920> decoded{};
            std::size_t packets=0,receipts=0;
            bool audible=false,complete=false;
            const auto session_time=sample.steady;
            const auto wall_start=InitState::Clock::now();
            const auto wall_end=wall_start+10s;
            const auto refresh_time=[&](){
                sample.steady=session_time+(InitState::Clock::now()-wall_start);
                return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    sample.steady.time_since_epoch()).count());
            };
            while(InitState::Clock::now()<wall_end){
                const auto before=refresh_time();
                const auto round=runtime.run_once(queue,media_reactor,before,25,3,raw,scratch);
                expect(!round.error&&round.count==1&&!round.completed.count&&
                    !round.polled.control_events,"owned media shared wait");
                const auto& dispatch=round.dispatched[0].connection;
                expect(dispatch.kind==ConnectionDispatchKind::idle||
                    (dispatch.kind==ConnectionDispatchKind::io&&dispatch.io&&
                     (dispatch.io->step==H::progress||dispatch.io->step==H::waiting)),
                    "owned media connection progress");
                if(dispatch.io&&dispatch.io->datagram_sent){
                    const auto& header=dispatch.io->transmitted_header;
                    expect(header&&header->type==type&&header->packet_id==first_id+receipts,
                        "real media exact kernel send receipt");
                    ++receipts;
                }
                for(;;){
                    const auto bytes=recv(peer.fd,raw.data(),raw.size(),MSG_DONTWAIT);
                    if(bytes<0){
                        if(errno==EINTR)continue;
                        expect(errno==EAGAIN||errno==EWOULDBLOCK,"owned peer nonblocking receive");
                        break;
                    }
                    expect(bytes>0&&packets<20,"owned media exact bounded packet count");
                    const auto packet=open_plain_packet(material,Direction::client_to_server,
                        std::span{raw}.first(static_cast<std::size_t>(bytes)));
                    const auto audio_offset=2+destination_prefix.size();
                    expect(packet&&packet->header.type==type&&packet->header.client_id==7&&
                        packet->header.packet_id==first_id+packets&&packet->payload.size()>audio_offset&&
                        packet->header.has(Flag::new_protocol)==group&&
                        read_be16(packet->payload.data())==first_id+packets&&
                        std::equal(destination_prefix.begin(),destination_prefix.end(),packet->payload.begin()+2),
                        "owned real Opus wire sequence, codec and destination");
                    const auto audio_bytes=packet->payload.subspan(audio_offset);
                    expect(opus_decode(decoder.get(),audio_bytes.data(),
                        static_cast<opus_int32>(audio_bytes.size()),decoded.data(),960,0)==960,
                        "owned wire decodes to 20 ms stereo");
                    audible=audible||std::any_of(decoded.begin(),decoded.end(),
                        [](opus_int16 value){return value>100||value< -100;});
                    ++packets;
                }
                (void)media_sink.notify_after_send(media_reactor,*token,round.polled.items[0],dispatch);
                expect(media_reactor.run_ready(refresh_time()),"owned real media dispatch");
                const auto result=media_reactor.outcome(*token);
                expect(result&&result->state!=MediaReactor::State::failed,"owned real media healthy");
                if(result->state==MediaReactor::State::completed&&packets==20){
                    expect(result->player_step.discarded_tail==0&&
                        result->player_step.exit_kind==MSSV_SESSION_EXIT_CODE&&
                        result->player_step.exit_value==0,"owned media natural EOF");
                    complete=true;break;
                }
            }
            const auto playout=media_reactor.playout(*token);
            expect(complete&&audible&&packets==20&&receipts==20&&playout&&
                playout->accepted_packets==receipts,
                "owned real FFmpeg staged, sent, peer received and decoded counts match");
            expect(media_reactor.detach(*token)&&media.stop(100,1000)==0&&
                mssv_session_active_count()==0,"owned real media cleanup");
        };
        const std::array<std::uint8_t,1> channel_prefix{5};
        run_media(audio_sink,Type::voice,false,1,channel_prefix);
        run_media(whisper_sink,Type::voice_whisper,false,2,std::span{targeted_bytes}.subspan(2,13));
        run_media(group_sink,Type::voice_whisper,true,22,std::span{grouped_bytes}.subspan(2,11));
        std::cout<<"owned FFmpeg to confirmed UDP: 20 stereo Opus packets decoded per destination\n";
    }
#endif
    // Use a fresh sink for each generation; a retired binding cannot
    // discard a replacement's staged audio even on the same connection.
    AudioFixture old_track,new_track;
    AudioReactor tracks;
    AudioSink old_sink(poll_set,*handle,1,1,VoiceCodec::opus_music,voice_clock,&sample.steady);
    AudioSink new_sink(poll_set,*handle,1,1,VoiceCodec::opus_music,voice_clock,&sample.steady);
    const auto old_token=tracks.attach(old_track,old_sink);
    expect(old_token&&tracks.run_ready(audio_now)&&
        !poll_set.discard_staged_voice(*handle,2,1,sample.steady)&&
        !poll_set.discard_staged_voice(*handle,1,2,sample.steady)&&
        !new_sink.retire_track(tracks,*old_token)&&
        poll_set.stage_voice(*handle,1,1,sample.steady,VoiceCodec::opus_music,audio)==V::busy,
        "stale epoch, attempt and wrong sink preserve staged old audio");
    expect(old_sink.retire_track(tracks,*old_token)&&!tracks.interest(*old_token)&&
        old_sink.send(audio)==AudioSink::Result::failed,"old track retired and unstaged");
    const auto new_token=tracks.attach(new_track,new_sink);
    expect(new_token&&new_token->generation!=old_token->generation&&tracks.run_ready(audio_now)&&
        !old_sink.retire_track(tracks,*new_token)&&!new_sink.retire_track(tracks,*old_token)&&
        poll_set.stage_voice(*handle,1,1,sample.steady,VoiceCodec::opus_music,audio)==V::busy,
        "replacement staged and isolated from old track retirement");
    expect(new_sink.retire_track(tracks,*new_token),"replacement retires");
    std::cout<<"owned track retirement: stale generation rejected, replacement isolated\n";
    const auto connected=poll_set.snapshot(*handle,sample.steady);
    expect(connected.has_value(),"capture current transport for decoder startup");
    const ConnectionPollItem start_item{*handle,*connected};
    const auto fake_cleanup=[](void*) noexcept {return 0;};
    expect(queue.submit_cleanup(*handle,sample.steady,fake_cleanup,nullptr)&&
        queue.hold_media_work(*handle,sample.steady)&&poll_set.current(start_item,sample.steady),
        "detached track can be reaped without leasing the current transport");
    readable(queue.fd());
    const auto live_cleanup=queue.collect();
    expect(live_cleanup.wake_ok&&live_cleanup.count==1&&live_cleanup.items[0].released&&
        live_cleanup.items[0].cleanup_result==0&&poll_set.current(start_item,sample.steady),
        "cleanup leaves the same transport available for another track");
    auto old_start=start_item;
    ++old_start.plan.epoch;
    const auto fake_start=[](void*,std::stop_token) noexcept {return 0;};
    expect(!queue.submit_media_start(old_start,sample.steady,fake_start,nullptr)&&
        queue.submit_media_start(start_item,sample.steady,fake_start,nullptr)&&
        !queue.submit_media_start(start_item,sample.steady,fake_start,nullptr)&&
        poll_set.current(start_item,sample.steady),
        "decoder startup uses a bounded worker slot while leaving UDP available");
    const auto request=poll_set.request(*handle,1,1,sample.steady,"whoami",{},42,5000,command_buffer);
    expect(request.status==TrackedSendStatus::staged&&request.request,
        "owner stages tracked request");
    expect(!poll_set.stop(*handle,2)&&poll_set.stop(*handle,1)&&!owner.ready()&&owner.attempt()==0,
        "owner closes confirmed session");
#ifdef MSSV_TEST_OWNED_FFMPEG
    expect(replacement_receive_owner->count(1).status==MSSV_VOICE_MIX_STALE&&
        replacement_receive_owner->pull(1,observer_pcm).status==MSSV_VOICE_MIX_STALE&&
        !replacement_receive_observer->add_sender(1,8,3000),
        "transport stop retires decoder, buffered PCM and consent");
    std::cout<<"VOICE_OBSERVER_LIFECYCLE_PASS authenticated receive, detach and stop\n";
#endif
    const auto* endpoint=reinterpret_cast<const sockaddr*>(&address);
    const std::string_view replacement="clientinit client_nickname=bot";
    const auto replacement_time=sample.steady+1s;
    expect(!owner.start(endpoint,len,ClientHandshakeMode::legacy,2,replacement_time,replacement_time+10s,replacement)&&
        owner.attempt()==0,"owner refuses replacement while old request needs recovery");
    expect(!poll_set.recover(*handle,2),"stale recovery cannot drain old request");
    const auto abandoned=poll_set.recover(*handle,1);
    expect(abandoned&&abandoned->token==42&&abandoned->code==request.request->code&&
        !poll_set.recover(*handle,1),"owner returns abandoned request exactly once");
    expect(queue.hold_media_work(*handle,sample.steady)&&
        !poll_set.detach(*handle)&&!poll_set.current(start_item,sample.steady),
        "retired startup keeps the registration alive until collection");
    readable(queue.fd());
    const auto started=queue.collect();
    expect(started.wake_ok&&started.count==1&&started.items[0].kind==Queue::WorkKind::media_start&&
        started.items[0].released&&started.items[0].state==mssv::WorkerCompletionState::finished&&
        started.items[0].start_result==0&&started.items[0].handle==*handle&&
        started.items[0].epoch==1&&started.items[0].attempt==1&&queue.outstanding()==0,
        "decoder completion returns the original transport identity and releases retirement lease");
    expect(queue.submit_cleanup(*handle,sample.steady,fake_cleanup,nullptr),
        "retired decoder can reuse the same slot for cleanup");
    readable(queue.fd());
    const auto reaped=queue.collect();
    expect(reaped.wake_ok&&reaped.count==1&&reaped.items[0].kind==Queue::WorkKind::media_cleanup&&
        reaped.items[0].released&&reaped.items[0].cleanup_result==0&&
        poll_set.detach(*handle)&&!poll_set.stop(*handle,1),"cleanup releases the transport slot");
    queue.shutdown();
    expect(!queue.can_submit()&&!queue.take(),"worker shutdown after drain");
    expect(audio_sink.send(audio)==AudioSink::Result::failed&&
        whisper_sink.send(audio)==AudioSink::Result::failed&&group_sink.send(audio)==AudioSink::Result::failed,
        "detached connection rejects old playback bindings for all destinations");
    expect(owner.start(endpoint,len,ClientHandshakeMode::legacy,2,replacement_time,replacement_time+10s,replacement)==2,
        "owner replacement starts after recovery without consuming an attempt on rejection");
    expect(owner.service_io(1,replacement_time,true,true,raw,scratch).step==H::stale&&
        !owner.stop(1)&&owner.stop(2),"owner stale callbacks cannot affect recovered replacement");
}
void owned_reconnect_lifecycle()
{
    using namespace std::chrono_literals;
    using H=OwnedHandshakeStep;
    const InitState::Time start{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"retry peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"retry bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"retry address");
    Identity identity,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(identity.import_scalar(scalar),"retry identity");
    scalar.back()=2;PublicPoint pin{};
    expect(server.import_scalar(scalar)&&server.public_point(pin),"retry pin");
    std::array<char,64> body{};
    OwnedConnection<2,2> owner(identity,pin,body);
    ReconnectConfig config;
    OwnedReconnect<2,2> retry(owner,config);
    ReconnectLaunch launch{reinterpret_cast<const sockaddr*>(&address),len,
        ClientHandshakeMode::legacy,1,start+1s,"clientinit client_nickname=bot"};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    expect(retry.start(start,launch)&&retry.epoch()==1&&retry.transport_attempt()==1&&
        retry.phase()==ReconnectPhase::attempt&&!retry.confirmed(1,start),
        "retry initial attempt not confirmed");
    expect(owner.service_io(1,start+1s,false,false,raw,scratch).step==H::failed&&
        owner.attempt()==0,"retry transport already timed out");
    expect(retry.failed(1,ReconnectReason::timeout,start+1s)&&retry.deadline_ms()==2000&&
        retry.phase()==ReconnectPhase::waiting,"retry first configured delay");
    launch.timestamp=2;launch.deadline=start+3s;
    expect(!retry.retry(1,start+1999ms,launch)&&!retry.retry(2,start+2s,launch)&&
        retry.retry(1,start+2s,launch)&&retry.epoch()==2&&retry.transport_attempt()==2,
        "retry timer claimed exactly once");
    expect(!retry.retry(1,start+2s,launch)&&!retry.failed(1,ReconnectReason::timeout,start+2s)&&
        !retry.stop(1)&&owner.attempt()==2,"retry stale logical callbacks isolated");
    expect(retry.failed(2,ReconnectReason::timeout,start+3s)&&retry.deadline_ms()==5000&&
        owner.attempt()==0,"retry second configured delay and active transport cleanup");
    launch.timestamp=3;launch.deadline=start+6s;
    expect(retry.retry(2,start+5s,launch)&&retry.epoch()==3&&
        retry.failed(3,ReconnectReason::ban,start+5s)&&retry.phase()==ReconnectPhase::stopped&&
        !retry.deadline_ms()&&owner.attempt()==0,"retry disabled ban strategy");
    expect(retry.start(start+5s,launch)&&retry.epoch()==4&&
        retry.failed(4,ReconnectReason::timeout,start+5s)&&retry.deadline_ms()==6000&&
        retry.stop(4)&&!retry.retry(4,start+6s,launch),"retry cancellation while waiting");
    launch.deadline=start+7s;launch.clientinit="invalid";
    expect(!retry.start(start+6s,launch)&&retry.phase()==ReconnectPhase::stopped&&
        owner.attempt()==0,"retry invalid launch stops without implicit loop");
}
void native_http_local_pool()
{
    using Pool=NativeHttpLocalPool<2,1024>;
    using namespace std::chrono_literals;
    const auto now=Pool::Time{};
    // Abstract local fixture: no filesystem entry, no public IP or port.
    Fd listener{socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0)};
    expect(listener.fd>=0,"HTTP pool fixture socket");
    sockaddr_un address{};address.sun_family=AF_UNIX;
    const auto name="mssv-http-pool-test-"+std::to_string(getpid());
    std::copy(name.begin(),name.end(),address.sun_path+1);
    const auto len=static_cast<socklen_t>(offsetof(sockaddr_un,sun_path)+1+name.size());
    expect(bind(listener.fd,reinterpret_cast<sockaddr*>(&address),len)==0&&listen(listener.fd,4)==0,
        "HTTP pool fixture bind/listen");
    Pool pool;
    expect(pool.adopt_listener(listener.fd,getuid(),1s),"HTTP pool trusted local listener");
    listener.fd=-1;
    const auto connect_peer=[&](){
        const int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
        expect(fd>=0&&connect(fd,reinterpret_cast<sockaddr*>(&address),len)==0,
            "HTTP pool fixture connect");
        return fd;
    };
    Fd a{connect_peer()},b{connect_peer()};
    const auto rights=[](void*,const ApiPrincipal& p,std::string_view command,
        const ApiReadScope& scope) noexcept{
        return p.status==ApiAuthStatus::anonymous&&command=="cmd.bot.list"&&
            scope.kind==ApiReadScope::Kind::global;
    };
    const auto dispatch=[&](Pool::Round& round,Pool::Time at){
        pool.dispatch<4>(round,at,true,nullptr,nullptr,rights,nullptr,{},{});
    };
    const auto ready=[&](Pool::Time at){
        auto round=pool.prepare(at,0);
        expect(poll(round.fds.data(),round.count,0)>=0,"HTTP pool poll");
        dispatch(round,at);return round;
    };
    (void)ready(now);(void)ready(now);
    expect(pool.size()==2&&pool.prepare(now,5000).count==2&&
        pool.prepare(now,5000).timeout_ms==1000,"HTTP pool full backpressure and deadline clamp");
    constexpr std::string_view request="GET /api/bot/list HTTP/1.1\r\nHost: x\r\n\r\n";
    expect(send(a.fd,request.data(),request.size(),MSG_NOSIGNAL)==static_cast<ssize_t>(request.size()),
        "HTTP pool first peer request");
    auto stale=ready(now);
    (void)ready(now);
    std::array<char,1024> wire{};
    const auto n=recv(a.fd,wire.data(),wire.size(),MSG_DONTWAIT);
    expect(n>0&&std::string_view(wire.data(),static_cast<std::size_t>(n)).ends_with("\r\n\r\n[]")&&
        pool.size()==1,"HTTP pool first peer finishes while second stalls");
    Fd c{connect_peer()};
    (void)ready(now);
    expect(pool.size()==2,"HTTP pool reuses released slot");
    dispatch(stale,now); // old first slot generation must not affect c
    expect(pool.size()==2,"HTTP pool ignores old readiness after reuse");
    auto expired=pool.prepare(now+1s,5000);
    expect(expired.timeout_ms==0,"HTTP pool expired connections wake");
    dispatch(expired,now+1s);
    expect(pool.size()==0,"HTTP pool all absolute deadlines cleaned");
    pool.shutdown();
    expect(pool.prepare(now+1s,0).count==0,"HTTP pool shutdown closes listener");
    std::cout<<"Native HTTP local pool: verified peer admission, concurrent sockets, capacity and stale readiness PASS\n";
}
void native_http_local_connection()
{
    using Connection=NativeHttpReadConnection<1024>;
    using Phase=Connection::Phase;
    using namespace std::chrono_literals;
    const auto now=Connection::Time{};
    int pair[2]{};
    expect(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,pair)==0,
        "HTTP local stream pair");
    Fd peer{pair[1]},owner{pair[0]};
    Connection connection;
    expect(!connection.adopt(owner.fd,now,now+1s,false)&&
        !connection.adopt(owner.fd,now,now,true),"HTTP local trust/deadline admission");
    expect(connection.adopt(owner.fd,now,now+1s,true),"HTTP local verified adoption");
    owner.fd=-1;
    unsigned checks=0;
    const auto rights=[](void* context,const ApiPrincipal& p,std::string_view command,
        const ApiReadScope& scope) noexcept{
        ++*static_cast<unsigned*>(context);
        return p.status==ApiAuthStatus::authenticated&&p.user()=="test"&&
            command=="cmd.bot.list"&&scope.kind==ApiReadScope::Kind::global;
    };
    const auto token=[](void*,std::string_view uid) noexcept->std::optional<std::string_view>{
        return uid=="test"?std::optional<std::string_view>{"token"}:std::nullopt;
    };
    const auto step=[&](Connection& c,Connection::Time time,short events){
        c.step<4>(time,events,false,token,nullptr,rights,&checks,{},{});
    };
    const auto send_part=[&](int fd,std::string_view part){
        expect(send(fd,part.data(),part.size(),MSG_NOSIGNAL)==static_cast<ssize_t>(part.size()),
            "HTTP local send fragment");
    };
    send_part(peer.fd,"GET /api/bot/list HTTP/1.1\r\nHost: x\r\n");
    step(connection,now,POLLIN);
    expect(connection.phase()==Phase::reading&&checks==0,"HTTP local incomplete not dispatched");
    send_part(peer.fd,"Authorization: Basic dGVzdDp0b2tlbg==\r\n\r\n");
    step(connection,now,POLLIN);
    expect(connection.phase()==Phase::writing&&checks==1&&connection.interest()==POLLOUT,
        "HTTP local authenticated dispatch once");
    step(connection,now,POLLOUT);
    expect(connection.phase()==Phase::closed&&connection.fd()==-1,"HTTP local close after response");
    std::array<char,1024> wire{};
    auto n=recv(peer.fd,wire.data(),wire.size(),0);
    expect(n>0&&std::string_view(wire.data(),static_cast<std::size_t>(n)).starts_with("HTTP/1.1 200 OK\r\n")&&
        std::string_view(wire.data(),static_cast<std::size_t>(n)).ends_with("\r\n\r\n[]")&&
        recv(peer.fd,wire.data(),wire.size(),0)==0,"HTTP local real stream success and EOF");
    int denied[2]{};
    expect(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,denied)==0,
        "HTTP denied pair");
    Fd denied_peer{denied[1]},denied_owner{denied[0]};
    Connection unauthorized;
    expect(unauthorized.adopt(denied_owner.fd,now,now+1s,true),"HTTP denied adopt");
    denied_owner.fd=-1;
    send_part(denied_peer.fd,"GET /api/bot/list HTTP/1.1\r\nHost: x\r\n\r\n");
    step(unauthorized,now,POLLIN);step(unauthorized,now,POLLOUT);
    n=recv(denied_peer.fd,wire.data(),wire.size(),0);
    expect(n>0&&std::string_view(wire.data(),static_cast<std::size_t>(n)).starts_with("HTTP/1.1 401 Unauthorized\r\n")&&
        checks==1&&unauthorized.phase()==Phase::closed,"HTTP local denied without rights");
    int stalled[2]{};
    expect(socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,stalled)==0,
        "HTTP deadline pair");
    Fd stalled_peer{stalled[1]},stalled_owner{stalled[0]};
    Connection timeout;
    expect(timeout.adopt(stalled_owner.fd,now,now+1s,true),"HTTP deadline adopt");
    stalled_owner.fd=-1;
    send_part(stalled_peer.fd,"GET ");
    step(timeout,now,POLLIN);
    step(timeout,now+1s,0);
    expect(timeout.phase()==Phase::closed&&checks==1,"HTTP absolute deadline cleanup");
    std::cout<<"Native HTTP local stream: nonblocking fragments, authenticated JSON, denial and deadline cleanup PASS\n";
}
void native_http_response_framing()
{
    using W=HttpWriteStatus;
    using A=BotReadApiStatus;
    using H=HttpReadStatus;
    const auto request=parse_native_http_read_request(
        "GET /api/bot/list HTTP/1.1\r\nHost: test.invalid\r\n\r\n");
    std::array<char,1024> output{};
    output.fill('X');const auto untouched=output;
    const BotReadApiResult ok{A::ready,2,2};
    const auto measure=write_native_http_read_response(request,ok,"[]",{});
    expect(measure.status==W::capacity&&measure.http_status==200&&measure.size==0,
        "HTTP response sizing");
    const auto short_write=write_native_http_read_response(request,ok,"[]",
        std::span{output}.first(measure.required-1));
    expect(short_write.status==W::capacity&&output==untouched,
        "HTTP response no partial write");
    const auto complete=write_native_http_read_response(request,ok,"[]",
        std::span{output}.first(measure.required));
    constexpr std::string_view expected="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
        "Content-Length: 2\r\nCache-Control: no-cache, no-store, must-revalidate\r\n"
        "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n[]";
    expect(complete.status==W::ready&&complete.size==complete.required&&
        std::string_view(output.data(),complete.size)==expected&&output[complete.size]=='X',
        "HTTP exact successful framing");
    output=untouched;
    expect(write_native_http_read_response(request,ok,"[",output).status==W::invalid&&
        write_native_http_read_response({H::incomplete},ok,"[]",output).status==W::incomplete&&
        output==untouched,"HTTP invalid or incomplete writes nothing");
    const auto error=[&](A status,unsigned code){
        const auto r=write_native_http_read_response(request,{status},"PRIVATE",output);
        expect(r.status==W::ready&&r.http_status==code,"HTTP error status");
        const auto wire=std::string_view(output.data(),r.size);
        const auto sep=wire.find("\r\n\r\n");
        expect(sep!=std::string_view::npos&&wire.find("PRIVATE")==std::string_view::npos&&
            wire.find("Connection: close\r\n")!=std::string_view::npos&&
            wire.find("Content-Length: "+std::to_string(wire.size()-sep-4)+"\r\n")!=
                std::string_view::npos,"HTTP error fixed body and byte length");
        return std::string(wire);
    };
    const auto auth=error(A::unauthorized,401);
    expect(auth.find("WWW-Authenticate: Basic realm=\"TS3AudioBot\"\r\n")!=std::string::npos&&
        auth.find("\"ErrorCode\":2")!=std::string::npos,"HTTP 401 challenge");
    const auto forbidden=error(A::forbidden,403);
    expect(forbidden==error(A::not_found,403),"HTTP hide denied/missing target distinction");
    (void)error(A::malformed,400);
    (void)error(A::unsupported,404);
    expect(error(A::method_not_allowed,405).find("Allow: GET\r\n")!=std::string::npos,
        "HTTP method allow header");
    (void)error(A::unavailable,503);
    (void)error(A::capacity,500);
    (void)error(A::invalid_snapshot,500);
    const auto head=parse_native_http_read_request(
        "HEAD /api/bot/list HTTP/1.1\r\nHost: test.invalid\r\n\r\n");
    const auto no_body=write_native_http_read_response(head,{A::method_not_allowed},{},output);
    expect(no_body.status==W::ready&&no_body.http_status==405&&
        std::string_view(output.data(),no_body.size).ends_with("\r\n\r\n"),
        "HTTP HEAD must omit response body");
    const auto bad=write_native_http_read_response({H::malformed},ok,"PRIVATE",output);
    expect(bad.status==W::ready&&bad.http_status==400&&
        std::string_view(output.data(),bad.size).find("PRIVATE")==std::string_view::npos,
        "HTTP malformed request cannot use success body");
    const auto large=write_native_http_read_response({H::too_large},ok,"PRIVATE",output);
    expect(large.status==W::ready&&large.http_status==431,"HTTP header limit response");
    std::cout<<"Native HTTP response: byte framing, redacted errors, existence hiding and atomic capacity PASS\n";
}
void native_http_read_framing()
{
    using S=HttpReadStatus;
    const std::string request="GET /api/bot/use/0/(/bot/info) HTTP/1.1\r\n"
        "Host: test.invalid\r\nAuthorization: Basic dGVzdDp0b2tlbg==\r\n"
        "Content-Length: 0\r\n\r\n";
    for(std::size_t n=0;n<request.size();++n){
        const auto part=parse_native_http_read_request(std::string_view(request).substr(0,n));
        expect(part.status==S::incomplete&&!part.authorization&&part.target.empty(),
            "HTTP fragment remains incomplete without credential views");
    }
    const auto parsed=parse_native_http_read_request(request);
    expect(parsed.status==S::ready&&parsed.method=="GET"&&
        parsed.target=="/api/bot/use/0/(/bot/info)"&&
        parsed.authorization=="Basic dGVzdDp0b2tlbg==","HTTP complete raw target and auth");
    const auto anonymous=parse_native_http_read_request("GET /api/bot/list HTTP/1.1\r\nhost: x\r\n\r\n");
    expect(anonymous.status==S::ready&&!anonymous.authorization,"HTTP header absent");
    const auto empty=parse_native_http_read_request(
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nAuthorization:\t \r\n\r\n");
    expect(empty.status==S::ready&&empty.authorization&&empty.authorization->empty(),
        "HTTP empty authorization remains present");
    for(const auto bad:{
        "GET /api/bot/list HTTP/1.1\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\nHost: x\n\n",
        "GET /api/bot/list HTTP/1.1\rHost: x\r\n\r\n",
        "GET /api/bot/list HTTP/1.0\r\nHost: x\r\n\r\n",
        "GET  /api/bot/list HTTP/1.1\r\nHost: x\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nHOST: y\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nAuthorization: a\r\naUTHORIZATION: b\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nAuthorization : a\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\n Authorization: a\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nContent-Length: 1\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nContent-Length: 0\r\ncontent-length: 0\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n\r\n",
        "GET /api/bot/list HTTP/1.1\r\nHost: x\r\n\r\nX"})
        expect(parse_native_http_read_request(bad).status==S::malformed,
            "HTTP rejects ambiguous framing or body");
    expect(parse_native_http_read_request(request+request).status==S::malformed,
        "HTTP rejects pipelined input");
    expect(parse_native_http_read_request(std::string(native_http_read_limit,'x')).status==S::too_large&&
        parse_native_http_read_request(std::string(native_http_read_limit+1,'x')).status==S::too_large,
        "HTTP bounded incomplete input");
    std::string many="GET /api/bot/list HTTP/1.1\r\nHost: x\r\n";
    for(unsigned i=0;i<64;++i)many+="X: y\r\n";
    many+="\r\n";
    expect(parse_native_http_read_request(many).status==S::too_large,"HTTP bounded header count");
    std::cout<<"Native HTTP read framing: fragments, duplicate auth, body and pipeline rejection PASS\n";
}
void native_bot_read_api_dispatch()
{
    using S=BotReadApiStatus;
    using K=ApiReadScope::Kind;
    using B=PanelBotStatus;
    struct Policy {
        unsigned calls=0;
        bool global=true,other=false,offline=true,anonymous=false,info=true;
        std::uint64_t generation=7;
    } policy;
    const auto lookup=[](void*,std::string_view uid) noexcept
        ->std::optional<std::string_view>{
        return uid=="test"?std::optional<std::string_view>{"token"}:std::nullopt;
    };
    const auto rights=[](void* context,const ApiPrincipal& p,std::string_view command,
        const ApiReadScope& scope) noexcept{
        auto& f=*static_cast<Policy*>(context);++f.calls;
        if(p.status==ApiAuthStatus::anonymous&&!f.anonymous)return false;
        if(p.status==ApiAuthStatus::authenticated&&p.user()!="test")return false;
        if(command=="cmd.bot.info"&&!f.info)return false;
        if(scope.kind==K::global)return f.global;
        if(scope.kind==K::offline_template)return f.offline&&scope.name=="offline";
        return scope.registration&&(scope.registration->id==0?
            scope.registration->generation==f.generation:f.other);
    };
    std::array<ActiveBotView,2> active{{
        {{0,7},{0,1},"radio-a","test.invalid",B::connected},
        {{1,1},{1,1},"radio-b",{},B::connecting}
    }};
    const std::array<OfflineBotTemplateView,1> templates{{{"offline","off.invalid"}}};
    std::array<char,512> buffer{};
    buffer.fill('X');const auto untouched=buffer;
    constexpr std::string_view valid="Basic dGVzdDp0b2tlbg==";
    const auto call=[&](std::string_view path,std::optional<std::string_view> auth=
        std::string_view{"Basic dGVzdDp0b2tlbg=="},bool use_policy=true){
        return dispatch_bot_read_api<4>("GET",path,auth,true,lookup,nullptr,
            use_policy?+rights:nullptr,&policy,active,templates,buffer);
    };
    expect(call("/api/bot/list","Basic invalid").status==S::unauthorized&&
        policy.calls==0&&buffer==untouched,"read API authenticates before rights and output");
    expect(call("/api/bot/list",{}).status==S::forbidden&&buffer==untouched,
        "read API anonymous is not authorized by authentication alone");
    expect(call("/api/bot/list",valid,false).status==S::forbidden&&buffer==untouched,
        "read API missing policy denies");
    policy.global=false;
    expect(call("/api/bot/use/999/(/bot/info)").status==S::forbidden&&buffer==untouched,
        "read API command denial before missing target");
    policy.global=true;
    expect(call("/api/bot/list").status==S::forbidden&&buffer==untouched,
        "read API list cannot leak another bot");
    expect(call("/api/bot/use/1/(/bot/info)").status==S::forbidden&&buffer==untouched,
        "read API selected bot scope");
    policy.info=false;
    expect(call("/api/bot/use/0/(/bot/info)").status==S::forbidden&&buffer==untouched,
        "read API nested command right required");
    policy.info=true;
    active[0].registration.generation=8;
    expect(call("/api/bot/use/0/(/bot/info)").status==S::forbidden&&buffer==untouched,
        "read API recycled ID needs new generation authorization");
    active[0].registration.generation=7;
    const auto result=call("/api/bot/use/0/(/bot/info)");
    expect(result.status==S::ready&&std::string_view(buffer.data(),result.size)==
        R"json({"Id":0,"Name":"radio-a","Server":"test.invalid","Status":2})json",
        "read API authorized nested info response");
    buffer=untouched;
    expect(call("/api/bot/info/template/radio-b").status==S::forbidden&&buffer==untouched,
        "read API active template cannot bypass scope");
    policy.offline=false;
    expect(call("/api/bot/info/template/offline").status==S::forbidden&&buffer==untouched,
        "read API offline template scope");
    policy.offline=true;
    const auto off=call("/api/bot/info/template/offline");
    expect(off.status==S::ready&&std::string_view(buffer.data(),off.size)==
        R"json({"Id":null,"Name":"offline","Server":"off.invalid","Status":0})json",
        "read API authorized offline info");
    buffer=untouched;
    expect(call("/api/bot/use/999/(/bot/info)").status==S::not_found&&
        call("/api/bot/info/template/missing").status==S::not_found&&buffer==untouched,
        "read API missing target no body");
    active[1].status.reset();
    expect(call("/api/bot/list").status==S::unavailable&&buffer==untouched,
        "read API leased snapshot unavailable");
    active[1].status=B::connecting;
    policy.other=true;
    const auto all=call("/api/bot/list");
    expect(all.status==S::ready&&std::string_view(buffer.data(),all.size).starts_with("[")&&
        std::string_view(buffer.data(),all.size).find("radio-b")!=std::string_view::npos,
        "read API all scopes explicitly authorized");
    buffer=untouched;
    expect(call("/api/bot/use/0/(/bot/disconnect)").status==S::unsupported&&buffer==untouched,
        "read API no mutation dispatch");
    std::cout<<"Native read API: authentication, command/scope rights, generation and bounded JSON PASS\n";
}
void native_api_authentication()
{
    using S=ApiAuthStatus;
    struct Fixture {
        bool active=true;
        unsigned calls=0;
    } fixture;
    const auto lookup=[](void* context,std::string_view uid) noexcept
        ->std::optional<std::string_view>{
        auto& f=*static_cast<Fixture*>(context);
        ++f.calls;
        if(f.active&&uid=="test")return "token";
        return std::nullopt;
    };
    expect(authenticate_native_api({},false,lookup,&fixture).status==S::denied&&
        authenticate_native_api({},true,lookup,&fixture).status==S::anonymous&&
        fixture.calls==0,"API auth explicit anonymous policy");
    // All credentials here are synthetic, never production tokens.
    const auto principal=authenticate_native_api("bAsIc dGVzdDp0b2tlbg==",false,lookup,&fixture);
    expect(principal.status==S::authenticated&&principal.user()=="test"&&fixture.calls==1,
        "API auth valid case insensitive Basic scheme");
    expect(authenticate_native_api("Basic dGVzdDp0b2tlbg==",true,nullptr).status==S::denied,
        "API auth missing lookup fails closed");
    const auto before=fixture.calls;
    for(const auto invalid:{
        "", "Basic", "Basic ", "Bearer dGVzdDp0b2tlbg==",
        "Basic  dGVzdDp0b2tlbg==", "Basic dGVzdDp0b2tlbg== ",
        "Basic dGVzdDp0b2tlbg=", "Basic dGVzdDp0b2tlbh==",
        "Basic dGVzdDp0b2tlbg=A", "Basic dGVzdDp0b2tlbg!!",
        "Basic dGVzdA==", "Basic OnRva2Vu", "Basic dGVzdDo=",
        "Basic dGVzdDp0b2sA", "Basic dGVzdDp0b2sK",
        "Basic dGVzdDrArw=="})
        expect(authenticate_native_api(invalid,true,lookup,&fixture).status==S::denied,
            "API auth malformed header never anonymous");
    expect(fixture.calls==before,"API auth rejects malformed credentials before lookup");
    const auto denied=authenticate_native_api("Basic dGVzdDp3cm9uZw==",true,lookup,&fixture);
    expect(denied.status==S::denied&&denied.user().empty(),"API auth wrong token no principal");
    expect(authenticate_native_api("Basic b3RoZXI6dG9rZW4=",true,lookup,&fixture).status==S::denied,
        "API auth unknown UID");
    fixture.active=false;
    expect(authenticate_native_api("Basic dGVzdDp0b2tlbg==",true,lookup,&fixture).status==S::denied,
        "API auth revoked/expired token rejected by active lookup");
    const std::string huge="Basic "+std::string(520,'A');
    expect(authenticate_native_api(huge,true,lookup,&fixture).status==S::denied,
        "API auth bounded header");
    std::cout<<"Native API Basic authentication: strict decoding, active token lookup and fail-closed anonymous policy PASS\n";
}
void native_bot_route_parsing()
{
    using S=BotRouteStatus;
    using K=BotRouteKind;
    const auto list=parse_bot_route("GET","/api/bot/list");
    expect(list.status==S::ready&&list.kind==K::list,"route exact bot list");
    auto route=parse_bot_route("GET","/api/bot/use/0/(/bot/info)");
    expect(route.status==S::ready&&route.kind==K::info&&route.id==0,"route nested bot info");
    route=parse_bot_route("GET","/api/bot/use/2147483647/(/bot/info)");
    expect(route.status==S::ready&&route.id==2147483647u,"route int32 max");
    route=parse_bot_route("GET","/api/bot/info/template/radio%20%28A%29%2F%252F%2B+");
    expect(route.status==S::ready&&route.kind==K::template_info&&
        route.template_name()=="radio (A)/%2F++","route decode argument once, no form decoding");
    route=parse_bot_route("GET","/api/bot/info/template/%D8%A2");
    expect(route.status==S::ready&&route.template_name()=="\xd8\xa2","route UTF-8 argument");
    for(const auto invalid:{
        "/api/bot/use/-1/(/bot/info)","/api/bot/use/2147483648/(/bot/info)",
        "/api/bot/use/%31/(/bot/info)","/api/bot/use//(/bot/info)",
        "/api/bot/info/template/","/api/bot/info/template/a/b",
        "/api/bot/info/template/a(/bot/list)","/api/bot/info/template/%00",
        "/api/bot/info/template/%0A","/api/bot/info/template/%C0%AF",
        "/api/bot/info/template/%","/api/bot/info/template/%GG",
        "/api/bot/list?x=1","/api/bot/list#x","http://test.invalid/api/bot/list",
        "/api/bot/info/template/a\\b"})
        expect(parse_bot_route("GET",invalid).status==S::malformed,"route malformed rejected");
    for(const auto unsupported:{
        "/api/bot/list/","/api/bot/%6cist","/api/bot/use/0/%28/bot/info%29",
        "/api/bot/use/0/(/bot/disconnect)","/api/bot/use/0/(/bot/info)/extra",
        "/api/bot/connect/template/radio","/api/xecute/(/bot/list)","/other"})
        expect(parse_bot_route("GET",unsupported).status==S::unsupported,
            "route unsupported cannot dispatch another command");
    expect(parse_bot_route("POST","/api/bot/list").status==S::method_not_allowed&&
        parse_bot_route("HEAD","/api/bot/list").status==S::method_not_allowed,
        "route method restriction");
    const std::string base="/api/bot/info/template/";
    expect(parse_bot_route("GET",base+std::string(128,'a')).status==S::ready&&
        parse_bot_route("GET",base+std::string(129,'a')).status==S::malformed&&
        parse_bot_route("GET",base+std::string(1024,'a')).status==S::malformed,
        "route bounded target and decoded name");
    std::cout<<"Native bot routes: exact read-only grammar, single decode and bounded rejection PASS\n";
}
void native_bot_json_projection()
{
    using S=PanelBotStatus;
    using R=BotJsonStatus;
    // Source-derived BotInfo JSON fixtures (Newtonsoft default settings):
    // exact casing, numeric enum, null fields and no transport metadata.
    const PanelBotInfoView active{0,"radio\"\\\xe2\x80\xa8","test.invalid",S::connected};
    const PanelBotInfoView offline{{},"radio-\xd8\xa2",{},S::offline};
    const PanelBotInfoView anonymous{1,{},std::string_view{},S::connecting};
    constexpr std::string_view expected_active=R"json({"Id":0,"Name":"radio\"\\\u2028","Server":"test.invalid","Status":2})json";
    constexpr std::string_view expected_offline="{\"Id\":null,\"Name\":\"radio-\xd8\xa2\",\"Server\":null,\"Status\":0}";
    constexpr std::string_view expected_anonymous=R"json({"Id":1,"Name":null,"Server":"","Status":1})json";
    std::array<char,512> buffer{};
    buffer.fill('X');
    const auto first=serialize_bot_info(active,buffer);
    expect(first.status==R::ready&&first.size==expected_active.size()&&
        first.required==first.size&&std::string_view(buffer.data(),first.size)==expected_active&&
        buffer[first.size]=='X',"bot JSON escaped active fixture and untouched suffix");
    const auto measured=serialize_bot_info(active,{});
    expect(measured.status==R::capacity&&measured.size==0&&measured.required==first.size,
        "bot JSON sizing without output");
    buffer.fill('X');
    const auto before=buffer;
    const auto short_result=serialize_bot_info(active,std::span{buffer}.first(first.size-1));
    expect(short_result.status==R::capacity&&short_result.size==0&&
        short_result.required==first.size&&buffer==before,"bot JSON short buffer atomic");
    const auto exact=serialize_bot_info(active,std::span{buffer}.first(first.size));
    expect(exact.status==R::ready&&std::string_view(buffer.data(),exact.size)==expected_active&&
        buffer[exact.size]=='X',"bot JSON exact capacity");
    BotCatalog<3> catalog{BotCatalogStatus::ready,{active,offline,anonymous},3};
    const std::string list_expected="["+std::string(expected_active)+","+
        std::string(expected_offline)+","+std::string(expected_anonymous)+"]";
    auto list=serialize_bot_list(catalog,buffer);
    expect(list.status==R::ready&&std::string_view(buffer.data(),list.size)==list_expected,
        "bot JSON list fixture");
    buffer.fill('X');
    const auto untouched=buffer;
    auto bad=catalog;bad.items[2].id.reset();
    expect(serialize_bot_list(bad,buffer).status==R::invalid&&buffer==untouched,
        "bot JSON invalid last item leaves no partial body");
    bad=catalog;bad.items[0].name="\xc0\xaf";
    expect(serialize_bot_list(bad,buffer).status==R::invalid&&buffer==untouched,
        "bot JSON rejects invalid UTF-8");
    bad=catalog;bad.items[0].server=std::string_view("a\0b",3);
    expect(serialize_bot_list(bad,buffer).status==R::invalid&&buffer==untouched,
        "bot JSON rejects embedded NUL");
    bad=catalog;bad.count=4;
    expect(serialize_bot_list(bad,buffer).status==R::invalid&&buffer==untouched,
        "bot JSON rejects invalid count");
    bad=catalog;bad.status=BotCatalogStatus::unavailable;
    expect(serialize_bot_list(bad,buffer).status==R::unavailable&&buffer==untouched,
        "bot JSON unavailable is not empty success");
    bad=catalog;bad.count=0;
    list=serialize_bot_list(bad,buffer);
    expect(list.status==R::ready&&list.size==2&&std::string_view(buffer.data(),2)=="[]",
        "bot JSON empty array");
    std::cout<<"Native bot JSON: bounded list/info, nullability, escaping and atomic capacity PASS\n";
}
void native_bot_catalog_projection()
{
    using S=PanelBotStatus;
    using R=BotCatalogStatus;
    // Independent source-derived fixture: named active, shadowed template,
    // offline template, then anonymous active (regardless of input order).
    const std::array<ActiveBotView,3> active{{
        {{0,1},{0,1},{},{},S::connecting},
        {{1,1},{1,1},"radio-a","active.invalid",S::connected},
        {{2,1},{2,1},"Radio-A",{},S::connecting},
    }};
    const std::array<OfflineBotTemplateView,2> templates{{
        {"radio-a","template.invalid"},
        {"radio-b","offline.invalid"},
    }};
    const auto catalog=project_bot_catalog<4>(active,templates);
    expect(catalog.status==R::ready&&catalog.count==4&&
        catalog.items[0].id==1&&catalog.items[0].name=="radio-a"&&
        catalog.items[0].server=="active.invalid"&&catalog.items[0].status==S::connected&&
        catalog.items[1].id==2&&catalog.items[1].name=="Radio-A"&&
        !catalog.items[1].server&&catalog.items[1].status==S::connecting&&
        !catalog.items[2].id&&catalog.items[2].name=="radio-b"&&
        catalog.items[2].server=="offline.invalid"&&catalog.items[2].status==S::offline&&
        catalog.items[3].id==0&&!catalog.items[3].name&&!catalog.items[3].server,
        "catalog managed group order, case, nullability and status");
    expect(catalog.by_id(0).has_value()&&!catalog.by_id(3)&&
        catalog.by_template("radio-a")->id==1&&
        !catalog.by_template("radio-b")->id&&!catalog.by_template("missing")&&
        !catalog.by_template(""),"catalog active ID and template lookup");
    const auto empty=project_bot_catalog<4>({},{});
    expect(empty.status==R::ready&&empty.count==0,"catalog empty result");
    const auto overflow=project_bot_catalog<3>(active,templates);
    expect(overflow.status==R::capacity&&overflow.count==0&&!overflow.by_id(1),
        "catalog capacity rejection has no partial result");
    auto invalid=active;
    invalid[1].status.reset();
    const auto unavailable=project_bot_catalog<4>(invalid,templates);
    expect(unavailable.status==R::unavailable&&unavailable.count==0&&
        !unavailable.by_template("radio-a"),"catalog leased bot is not false offline");
    invalid=active;invalid[1].registration.id=0;
    expect(project_bot_catalog<4>(invalid,templates).status==R::invalid,"catalog duplicate ID");
    invalid=active;invalid[2].name="radio-a";
    expect(project_bot_catalog<4>(invalid,templates).status==R::invalid,"catalog duplicate active name");
    invalid=active;invalid[1].status=S::offline;
    expect(project_bot_catalog<4>(invalid,templates).status==R::invalid,"catalog invalid active state");
    auto bad_templates=templates;bad_templates[1].name="radio-a";
    expect(project_bot_catalog<4>(active,bad_templates).status==R::invalid,"catalog duplicate template");
    bad_templates=templates;bad_templates[1].name="";
    expect(project_bot_catalog<4>(active,bad_templates).status==R::invalid,"catalog unnamed template rejected");
    bad_templates=templates;bad_templates[1].server="bad\naddress";
    expect(project_bot_catalog<4>(active,bad_templates).status==R::invalid,"catalog control bytes rejected");
    std::cout<<"Native bot catalog: managed group order, template shadowing, nullable fields and bounded failures PASS\n";
}
void native_bot_registry_lifecycle()
{
    using namespace std::chrono_literals;
    const InitState::Time now{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"registry loopback peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"registry bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"registry address");
    Identity ia,ib,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(ia.import_scalar(scalar),"registry identity A");
    scalar.back()=2;expect(ib.import_scalar(scalar),"registry identity B");
    scalar.back()=3;PublicPoint pin{};
    expect(server.import_scalar(scalar)&&server.public_point(pin),"registry pin");
    std::array<char,64> body_a{},body_b{};
    OwnedConnection<2,2> a(ia,pin,body_a),b(ib,pin,body_b);
    ReconnectConfig config;
    OwnedReconnect<2,2> ra(a,config),rb(b,config);
    using Set=ConnectionPollSet<2,2,2>;
    Set set;
    NativeBotRegistry<Set,2> registry(set);
    expect(!registry.attach(ra,"bad\nname","test.invalid",now),"registry control text rejected");
    const auto first=registry.attach(ra,"radio-a","test.invalid",now);
    expect(first&&first->id==0&&!registry.attach(rb,"radio-a","test.invalid",now)&&
        !registry.attach(ra,"different","test.invalid",now),"registry unique name and transport");
    const auto second=registry.attach(rb,"","",now);
    expect(second&&second->id==1&&registry.size()==2&&
        registry.by_name("radio-a")==first&&!registry.by_name("")&&registry.by_id(1)==second,
        "registry distinct ids and anonymous bot");
    const auto list=registry.list(now);
    expect(list.count==2&&list.items[0].name=="radio-a"&&
        list.items[0].server=="test.invalid"&&list.items[0].status==PanelBotStatus::connecting&&
        !list.items[1].name&&!list.items[1].server,"registry snapshot metadata");
    ReconnectLaunch launch{reinterpret_cast<const sockaddr*>(&address),len,
        ClientHandshakeMode::legacy,1,now+1s,"clientinit client_nickname=bot"};
    expect(registry.start(*first,now,launch)&&registry.start(*second,now,launch)&&
        !registry.start(*first,now,launch),"registry starts each transport once");
    const auto ha=registry.transport(*first),hb=registry.transport(*second);
    expect(ha&&hb&&*ha!=*hb&&set.wait(now,0).count==2,"registry shared real sockets");
    expect(!registry.release(*first,now,true)&&set.stop(*ha,1)&&
        !registry.release(*first,now,false)&&registry.release(*first,now,true),
        "registry retains until transport and media cleanup");
    const auto replacement=registry.attach(ra,"radio-a","test.invalid",now);
    expect(replacement&&replacement->id==first->id&&replacement->generation!=first->generation&&
        !registry.view(*first,now)&&!registry.start(*first,now,launch)&&
        !registry.release(*first,now,true)&&registry.view(*second,now).has_value(),
        "registry stale generation cannot affect replacement or other bot");
    registry.close_admission();
    expect(registry.closing()&&!registry.start(*replacement,now,launch)&&
        set.stop(*hb,1)&&registry.release(*second,now,true)&&
        registry.release(*replacement,now,true)&&registry.size()==0&&
        !registry.attach(ra,"radio-a","test.invalid",now)&&!a.attempt()&&!b.attempt(),
        "registry shutdown closes admission and drains registrations");
    std::cout<<"Native active bot registry: bounded IDs, stale generation and cleanup PASS\n";
}
void shared_connection_poll_set()
{
    using namespace std::chrono_literals;
    const InitState::Time start{};
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"poll peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"poll bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"poll address");
    Identity identity,server;
    std::array<std::uint8_t,32> scalar{};scalar.back()=1;
    expect(identity.import_scalar(scalar),"poll identity");
    scalar.back()=2;PublicPoint pin{};
    expect(server.import_scalar(scalar)&&server.public_point(pin),"poll pin");
    std::array<char,64> body_a{},body_b{};
    OwnedConnection<2,2> a(identity,pin,body_a),b(identity,pin,body_b);
    ReconnectConfig config;
    OwnedReconnect<2,2> ra(a,config),rb(b,config);
    ConnectionPollSet<2,2,2> set;
    const auto ha=set.attach(ra),hb=set.attach(rb);
    expect(ha&&hb&&!set.attach(ra),"poll unique registration");
    ReconnectLaunch launch{reinterpret_cast<const sockaddr*>(&address),len,
        ClientHandshakeMode::legacy,1,start+1s,"clientinit client_nickname=bot"};
    expect(ra.start(start,launch)&&rb.start(start,launch),"poll start two bots");
    using Queue=ConnectionWorkQueue<2,1,2,2,2>;
    Queue::ClockSample sample{start,0};
    Queue queue(set,[](void* context) noexcept {
        return *static_cast<const Queue::ClockSample*>(context);
    },&sample);
    using K=ConnectionDispatchKind;
    using H=OwnedHandshakeStep;
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    const auto invalid=queue.run_once(0,0,raw,scratch);
    expect(invalid.error==EINVAL&&!invalid.count&&
        queue.run_once(0,3,raw,raw).error==EINVAL,"iteration rejects invalid input");
    int media_pipe[2]{};
    expect(pipe(media_pipe)==0,"runtime media pipe");
    Fd media_read{media_pipe[0]},media_write{media_pipe[1]};
    struct MediaFixture {
        using Packet=mssv::NativePlaybackSession::Packet;
        using Step=mssv::NativePlaybackSession::Step;
        using Action=mssv::NativePlaybackSession::Action;
        int fd=-1;
        unsigned ticks=0;
        void pause() noexcept {}
        void resume() noexcept {}
        Step tick(std::uint64_t,Packet&) noexcept
        {
            ++ticks;Step step{};step.action=Action::wait;step.read_fd=fd;return step;
        }
    } media{media_read.fd};
    struct MediaSink final:mssv::AudioPacketSink {
        Result send(std::span<const std::uint8_t>) noexcept override {return Result::failed;}
    } media_sink;
    using MediaReactor=mssv::PlaybackReactor<MediaFixture,1>;
    MediaReactor playback;
    const auto media_token=playback.attach(media,media_sink);
    expect(media_token&&playback.run_ready(0)&&media.ticks==1&&
        !playback.interest(*media_token)->immediate,"runtime registers decoder read interest");
    const char media_byte='m';
    expect(write(media_write.fd,&media_byte,1)==1,"runtime media wake");
    using HttpPool=NativeHttpLocalPool<2,1024>;
    HttpPool http;
    Fd listener{socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0)};
    expect(listener.fd>=0,"unified HTTP listener");
    sockaddr_un local{};local.sun_family=AF_UNIX;
    const auto local_name="mssv-unified-test-"+std::to_string(getpid());
    std::copy(local_name.begin(),local_name.end(),local.sun_path+1);
    const auto local_len=static_cast<socklen_t>(offsetof(sockaddr_un,sun_path)+1+local_name.size());
    expect(bind(listener.fd,reinterpret_cast<sockaddr*>(&local),local_len)==0&&listen(listener.fd,4)==0&&
        http.adopt_listener(listener.fd,getuid(),5s),"unified HTTP listener admission");
    listener.fd=-1;
    Fd http_peer{socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0)};
    expect(http_peer.fd>=0&&connect(http_peer.fd,reinterpret_cast<sockaddr*>(&local),local_len)==0,
        "unified HTTP local peer");
    NativeServicePoll<Queue,MediaReactor,HttpPool> service(http);
    unsigned rights_calls=0;
    const auto rights=[](void* context,const ApiPrincipal& p,std::string_view command,
        const ApiReadScope& scope) noexcept{
        ++*static_cast<unsigned*>(context);
        return p.status==ApiAuthStatus::anonymous&&command=="cmd.bot.list"&&
            scope.kind==ApiReadScope::Kind::global;
    };
    const auto finish=[&](auto now){
        return service.finish_http<4>(now,true,nullptr,nullptr,rights,&rights_calls,{},{});
    };
    const auto iteration=service.wait(queue,playback,start,0,100,3,raw,scratch);
    expect(service.pending()&&http.size()==0&&
        service.wait(queue,playback,start,0,0,3,raw,scratch).error==EBUSY,
        "unified round waits for owner policy and rejects overlapping wait");
    expect(media.ticks==1&&playback.interest(*media_token)->immediate,
        "single wait marks media readiness without ticking before connection policy");
    expect(playback.run_ready(0)&&media.ticks==2,"owner dispatches media after connection policy");
    const auto& first=iteration.polled;
    expect(!iteration.error&&iteration.count==2&&!iteration.completed.count&&
        !first.error&&first.count==2&&first.items[0].handle==*ha&&
        first.items[1].handle==*hb&&set.current(first.items[0],start)&&
        (first.items[0].revents&POLLOUT)&&(first.items[1].revents&POLLOUT),
        "poll both writable sockets");
    for(std::size_t i=0;i<first.count;++i){
        const auto& sent=iteration.dispatched[i].connection;
        expect(sent.kind==K::io&&sent.io&&sent.io->step==H::progress,
            "poll dispatch sends each bot initial datagram");
        readable(peer.fd);
        const auto n=recv(peer.fd,raw.data(),raw.size(),0);
        expect(n>0&&open_init1_packet(Direction::client_to_server,
            std::span{raw}.first(static_cast<std::size_t>(n))),"poll actual bot datagram");
    }
    expect(finish(start)&&http.size()==1&&!finish(start)&&rights_calls==0,
        "unified same UDP/media wait accepts HTTP only after owner policy");
    constexpr std::string_view http_request="GET /api/bot/list HTTP/1.1\r\nHost: x\r\n\r\n";
    expect(send(http_peer.fd,http_request.data(),http_request.size(),MSG_NOSIGNAL)==
        static_cast<ssize_t>(http_request.size()),"unified HTTP request");
    const auto second=set.wait(start,0);
    expect(!second.error&&second.items[0].handle==*hb,"poll rotates order");
    expect(set.dispatch_one(second.items[0],start,raw,scratch).kind==K::idle,
        "poll no readiness no dispatch");
    expect(ra.failed(1,ReconnectReason::timeout,start)&&!set.current(first.items[0],start),
        "poll old snapshot rejected after transition");
    const auto waiting=set.wait(start+1s,100,-1,false);
    expect(!waiting.error&&waiting.items[0].plan.retry_deadline_ms==1000&&
        !waiting.items[0].plan.transport&&waiting.items[1].plan.transport,
        "poll retry deadline independent of other socket");
    expect(set.dispatch_one(first.items[0],start+1s,raw,scratch).kind==K::stale,
        "poll dispatcher rejects previous lifecycle");
    expect(set.dispatch_one(waiting.items[0],start+1s,raw,scratch).kind==K::retry,
        "poll exposes due retry without launching");
    const auto expired=set.dispatch_one(waiting.items[1],start+1s,raw,scratch);
    expect(expired.kind==K::io&&expired.io&&expired.io->step==H::failed&&b.attempt()==0,
        "poll services deadline without socket readiness");
    const auto failed=rb.plan(start+1s);
    expect(failed.report_failure,"poll exposes failure for policy classification");
    launch.deadline=start+2s;
    expect(set.retry(*ha,1,start+1s,launch)&&!set.current(waiting.items[0],start+1s),
        "poll retry epoch invalidates waiting snapshot");
    expect(set.detach(*ha)&&!set.detach(*ha),"poll detach once");
    const auto replacement=set.attach(ra);
    expect(replacement&&replacement->generation!=ha->generation&&
        !set.current(first.items[0],start+1s),"poll slot reuse invalidates old generation");
    int pipefds[2]{};
    expect(pipe(pipefds)==0,"poll control pipe");
    Fd read_end{pipefds[0]},write_end{pipefds[1]};
    const char wake='x';
    expect(write(write_end.fd,&wake,1)==1,"poll wake");
    const auto control=set.wait(start+1s,0,read_end.fd);
    expect(!control.error&&(control.control_events&POLLIN)&&!control.worker_events,"poll shared control wake");
    mssv::LinuxWorkerWake completion_wake;
    expect(completion_wake.fd()>=0&&!completion_wake.error(),"poll worker eventfd");
    mssv::LinuxWorkerWake::notify(&completion_wake);
    const auto both=set.wait(start+1s,0,read_end.fd,false,completion_wake.fd());
    expect(!both.error&&(both.control_events&POLLIN)&&(both.worker_events&POLLIN)&&
        both.count==control.count,"poll independent application and worker wakes");
    expect(set.wait(start+1s,0,read_end.fd,true,read_end.fd).error==EINVAL,
        "poll rejects duplicate wake descriptors");
    expect(completion_wake.drain(),"poll drains worker wake only");
    const auto app_only=set.wait(start+1s,0,read_end.fd,false,completion_wake.fd());
    expect(!app_only.error&&(app_only.control_events&POLLIN)&&!app_only.worker_events,
        "poll application wake remains independent");
    sample.steady=start+1s;
    const auto control_first=service.wait(queue,playback,start+1s,1'000'000'000,0,3,raw,scratch,read_end.fd);
    expect(!control_first.error&&control_first.polled.control_events&POLLIN&&
        control_first.count==0&&!control_first.completed.count&&
        media.ticks==2&&!playback.interest(*media_token)->immediate&&
        ra.epoch()==2&&rb.epoch()==1,"runtime prioritizes application control over ready media");
    expect(!service.pending()&&!finish(start+1s)&&rights_calls==0&&http.size()==1,
        "unified control wake cannot dispatch HTTP");
    char control_byte{};
    expect(read(read_end.fd,&control_byte,1)==1,"unified drain control");
    const auto http_read=service.wait(queue,playback,start+1s,1'000'000'000,0,3,raw,scratch,read_end.fd);
    expect(!http_read.error&&service.pending()&&rights_calls==0&&finish(start+1s)&&rights_calls==1,
        "unified next round dispatches HTTP after control");
    const auto http_write=service.wait(queue,playback,start+1s,1'000'000'000,0,3,raw,scratch,read_end.fd);
    expect(!http_write.error&&finish(start+1s)&&http.size()==0&&rights_calls==1,
        "unified sends once and closes");
    std::array<char,1024> http_wire{};
    const auto received=recv(http_peer.fd,http_wire.data(),http_wire.size(),MSG_DONTWAIT);
    expect(received>0&&std::string_view(http_wire.data(),static_cast<std::size_t>(received)).starts_with("HTTP/1.1 200 OK\r\n")&&
        std::string_view(http_wire.data(),static_cast<std::size_t>(received)).ends_with("\r\n\r\n[]"),
        "unified actual HTTP response");
    http.shutdown();
    std::array<pollfd,2> duplicate{{{media_read.fd,POLLIN,POLLIN},{media_read.fd,POLLIN,POLLIN}}};
    expect(set.wait(start+1s,0,-1,true,-1,duplicate).error==EINVAL&&
        !duplicate[0].revents&&!duplicate[1].revents,"runtime rejects duplicate auxiliary fds");
    std::array<pollfd,1> alias{{{read_end.fd,POLLIN,POLLIN}}};
    expect(set.wait(start+1s,0,read_end.fd,true,-1,alias).error==EINVAL&&!alias[0].revents,
        "runtime rejects auxiliary control alias");
    expect(playback.detach(*media_token),"runtime detaches media");
    queue.shutdown();
    expect(ra.stop(2)&&rb.stop(1)&&set.detach(*replacement)&&set.detach(*hb),
        "poll explicit teardown");
}
void unavailable_modern_backend()
{
    if(modern_key_available())return;
    TemporaryKey temporary;
    LicenseKey point{};point.fill(1);
    ModernSharedSecret secret{};secret.fill(1);
    UnverifiedLicenseChain chain{};
    expect(!temporary.generate()&&!temporary.import_clamped(point)&&!temporary.ready()&&
        !temporary.public_key(point)&&point==LicenseKey{}&&
        !temporary.shared_secret(point,secret)&&secret==ModernSharedSecret{},
        "disabled temporary key operations clear outputs");
    point.fill(1);
    expect(!derive_license_key(chain,point)&&point==LicenseKey{},"disabled derivation clears output");
    Identity identity;
    PublicPoint pin{};
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    ClientEkProof proof{};
    proof.proof_size=1;proof.public_key.fill(1);
    CryptoMaterial material;
    PendingSessionKeys pending;
    expect(!prepare_modern_session(temporary,identity,pin,{},{},{},0,alpha,beta,material,proof)&&
        !material.ready()&&!proof.proof_size&&proof.public_key==LicenseKey{},
        "disabled modern material preparation links and rejects");
    expect(pending.initialize(alpha,beta,shared),"independent pending material fixture");
    proof.proof_size=1;
    expect(!prepare_modern_session(temporary,identity,pin,{},{},{},0,alpha,beta,pending,proof)&&
        pending.ready()&&!proof.proof_size,"disabled preparation preserves ready pending material");
    std::array<char,320> command{};command.fill('x');
    const auto original=command;
    expect(!build_clientek_command(proof,command)&&command==original,
        "disabled serializer leaves storage unchanged");
}
void staged_clientek()
{
    using P=ReliablePoll;
    struct Capture {
        WireSend result=WireSend::would_block;
        std::array<std::uint8_t,normal_outgoing_limit> bytes{};
        std::size_t size=0;
        static WireSend send(void* context,std::span<const std::uint8_t> wire) noexcept
        {
            auto& c=*static_cast<Capture*>(context);
            std::copy(wire.begin(),wire.end(),c.bytes.begin());c.size=wire.size();
            return c.result;
        }
    } capture;
    ClientEkExchange exchange;
    std::array<char,64> command{};
    const std::string_view initial="clientek ek=AAAA proof=AQ==";
    std::copy(initial.begin(),initial.end(),command.begin());
    expect(!exchange.stage(1,0,30001,initial)&&exchange.stage(1,0,3000,
        {command.data(),initial.size()}),"bounded clientek stage");
    const auto schedule=exchange.schedule(1,0);
    expect(schedule&&schedule->write_interest&&schedule->deadline_ms==3000&&
        !exchange.schedule(2,0)&&!exchange.finish(1,0),"initial readiness and attempt gate");
    expect(exchange.poll(1,0,Capture::send,&capture)==P::blocked&&!exchange.accepted(),
        "blocked send not accepted");
    const auto first=capture.bytes;
    command.fill('x');
    capture.result=WireSend::accepted;
    expect(exchange.poll(1,1,Capture::send,&capture)==P::sent&&exchange.accepted()&&
        capture.bytes==first,"immutable wire after caller mutation");
    expect(exchange.poll(1,1000,Capture::send,&capture)==P::wait&&
        exchange.poll(1,1001,Capture::send,&capture)==P::sent&&capture.bytes==first,
        "retry interval and exact bytes");
    expect(!exchange.finish(2,1001)&&exchange.finish(1,1001)&&!exchange.active(),
        "explicit attempt handoff");
    expect(exchange.stage(2,2000,3000,initial)&&
        exchange.poll(2,3000,Capture::send,&capture)==P::failed&&!exchange.active(),
        "hard expiry clears stage");
    expect(exchange.stage(3,4000,5000,initial)&&
        exchange.poll(3,3999,Capture::send,&capture)==P::failed&&!exchange.active(),
        "clock rollback clears stage");
    capture.result=WireSend::fatal;
    expect(exchange.stage(4,5000,6000,initial)&&
        exchange.poll(4,5000,Capture::send,&capture)==P::failed&&!exchange.active(),
        "fatal transport clears stage");
}
void modern_transport_handoff()
{
    using S=UdpSocket::State;
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"modern peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"modern bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"modern address");
    std::array<char,64> body{};
    UdpCommandDriver<2,2> driver(body);
    expect(driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0&&driver.attempt()==1,
        "first transport attempt");
    driver.close_bootstrap();
    expect(driver.attempt()==0&&driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0&&
        driver.attempt()==2,"fresh transport attempt");
    const std::array<std::uint8_t,10> alpha{};
    const std::array<std::uint8_t,54> beta{};
    const std::array<std::uint8_t,64> shared{};
    PendingSessionKeys pending;
    expect(pending.initialize(alpha,beta,shared),"synthetic modern inputs");
    const std::string_view init="clientinit client_nickname=bot";
    const std::string_view ek="clientek ek=AAAA proof=AQ==";
    expect(!driver.activate_pending(2,pending,0,100,init)&&pending.ready(),
        "modern activation requires transport acceptance");
    expect(driver.send_clientek(1,ek).state==S::invalid&&
        driver.send_clientek(2,"clientek ek=AAAA").state==S::invalid,
        "stale attempt and malformed command");
    expect(driver.stage_clientek(2,0,100,ek)&&
        !driver.activate_pending(2,pending,0,100,init)&&
        driver.send_clientek(2,ek).state==S::invalid&&
        driver.poll_clientek(2,0)==ReliablePoll::sent,"staged clientek actual acceptance");
    readable(peer.fd);
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    sockaddr_in client{};socklen_t client_len=sizeof(client);
    auto n=recvfrom(peer.fd,raw.data(),raw.size(),0,reinterpret_cast<sockaddr*>(&client),&client_len);
    expect(n>0,"clientek datagram");
    const auto decoded=open_bootstrap_packet(Direction::client_to_server,
        std::span{raw}.first(static_cast<std::size_t>(n)),scratch);
    expect(decoded&&decoded->header.packet_id==1&&decoded->header.type==Type::command&&
        std::string_view(reinterpret_cast<const char*>(scratch.data()),decoded->size)==ek,
        "exact bootstrap clientek wire");
    expect(!driver.activate_pending(1,pending,0,100,init)&&pending.ready()&&
        driver.activate_pending(2,pending,0,100,init)==1&&!pending.ready()&&!driver.ready(),
        "attempt-checked modern activation");
    const auto early_payload=encode_ack(1);
    const auto early_size=seal_bootstrap_packet(Direction::server_to_client,
        Header{0,0,Type::ack,0},early_payload,raw);
    expect(early_size&&sendto(peer.fd,raw.data(),*early_size,0,
        reinterpret_cast<sockaddr*>(&client),client_len)==static_cast<ssize_t>(*early_size),
        "early ACK queued before clientinit");
    readable(driver.fd());
    expect(!driver.read_interest(1)&&driver.receive_one(1,0,raw,scratch)==UdpCommandInput::invalid&&
        driver.fd()>=0,"receive gate leaves early ACK queued");
    expect(driver.poll_send(1,1)==ReliablePoll::sent&&driver.read_interest(1),"modern clientinit sent");
    readable(peer.fd);n=recv(peer.fd,raw.data(),raw.size(),0);
    CryptoMaterial server;
    expect(n>0&&server.initialize(alpha,beta,shared),"modern material");
    const auto opened=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{raw}.first(static_cast<std::size_t>(n)),scratch);
    expect(opened&&opened->header.packet_id==2&&opened->header.type==Type::command,
        "modern counter continues after clientek");
    const auto reply=[&](std::span<const std::uint8_t> bytes){
        expect(sendto(peer.fd,bytes.data(),bytes.size(),0,reinterpret_cast<sockaddr*>(&client),client_len)==
            static_cast<ssize_t>(bytes.size()),"modern peer reply");readable(driver.fd());
    };
    using I=UdpCommandInput;
    const auto bootstrap_ack=[&](std::uint16_t acknowledged){
        const auto payload=encode_ack(acknowledged);
        const auto size=seal_bootstrap_packet(Direction::server_to_client,
            Header{0,0,Type::ack,0},payload,raw);
        expect(size.has_value(),"early ACK fixture");reply(std::span{raw}.first(*size));
    };
    expect(driver.receive_one(1,2,raw,scratch)==I::bootstrap_ack&&!driver.ready(),
        "queued early clientek ACK recognized as untrusted after send");
    bootstrap_ack(2);
    expect(driver.receive_one(1,2,raw,scratch)==I::ignored&&!driver.ready(),
        "public ACK cannot acknowledge encrypted clientinit");
    bootstrap_ack(1);
    expect(driver.receive_one(1,2,raw,scratch)==I::ignored,"early permission consumed");
    const auto payload=encode_ack(2);
    const auto ack_size=seal_encrypted_packet(server,Direction::server_to_client,Header{0,0,Type::ack,0},
        Sequence{0,0},payload,raw);
    expect(ack_size.has_value(),"session ACK fixture");reply(std::span{raw}.first(*ack_size));
    expect(driver.receive_one(1,3,raw,scratch)==I::admitted&&!driver.ready(),
        "same header ID still available to authenticated ACK replay lane");
    const std::string_view confirm="initserver aclid=7 virtualserver_welcomemessage";
    const auto confirm_size=seal_encrypted_packet(server,Direction::server_to_client,
        Header{0,0,Type::command,0},Sequence{0,0},
        {reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()},raw);
    expect(confirm_size.has_value(),"modern confirmation fixture");reply(std::span{raw}.first(*confirm_size));
    expect(driver.receive_one(1,4,raw,scratch)==I::admitted,"modern confirmation admitted");
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    expect(driver.take(1,4,Type::command,assembled,text).status==SessionGateOutput::confirmed&&
        driver.ready(),"only encrypted initserver confirms session");

    const auto expect_command_ack=[&](std::uint16_t acknowledged){
        expect(driver.poll_send(1,5)==ReliablePoll::sent,"send ordered command ACK");
        readable(peer.fd);
        const auto size=recv(peer.fd,raw.data(),raw.size(),0);
        expect(size>0,"read ordered command ACK");
        const auto ack=open_encrypted_packet(server,Direction::client_to_server,0,
            std::span{raw}.first(static_cast<std::size_t>(size)),scratch);
        expect(ack&&ack->header.type==Type::ack&&ack->header.client_id==7&&
            ack->size==2&&read_be16(scratch.data())==acknowledged,"authenticated command ACK in FIFO order");
    };
    // The test driver's two-slot ACK queue must begin the two-fragment
    // catalog empty, as it does after normal clientinit confirmation I/O.
    expect_command_ack(0);

    // An oversized group catalog is accepted by the ordered encrypted lane
    // and consumed without ending the live command session.
    std::string catalog="notifyservergrouplist";
    for(unsigned row=0;row<17;++row){
        if(row)catalog+='|';
        catalog+=" a b c d e f g h i j k l m n o p";
    }
    const auto catalog_bytes=std::span(reinterpret_cast<const std::uint8_t*>(catalog.data()),catalog.size());
    constexpr std::size_t split=350;
    expect(catalog_bytes.size()>split,"group catalog spans two datagrams");
    const auto send_catalog_part=[&](std::uint16_t id,std::span<const std::uint8_t> bytes){
        const auto n=seal_encrypted_packet(server,Direction::server_to_client,
            Header{id,0,Type::command,static_cast<std::uint8_t>(Flag::fragmented)},Sequence{id,0},bytes,raw);
        expect(n.has_value(),"authenticated group catalog fragment");
        reply(std::span{raw}.first(*n));
        expect(driver.receive_one(1,5,raw,scratch)==I::admitted,"group catalog fragment admitted");
    };
    send_catalog_part(1,catalog_bytes.first(split));
    send_catalog_part(2,catalog_bytes.subspan(split));
    const auto catalog_result=driver.take(1,5,Type::command,assembled,text);
    expect(catalog_result.status==SessionGateOutput::ignored&&catalog_result.size==0&&
        !catalog_result.response&&driver.ready(),"oversized group catalog cannot poison a confirmed session");
    expect_command_ack(1);
    expect_command_ack(2);
    const std::string_view next_command="notifyserveredited virtualserver_name=fixture";
    const auto next_size=seal_encrypted_packet(server,Direction::server_to_client,
        Header{3,0,Type::command,0},Sequence{3,0},
        {reinterpret_cast<const std::uint8_t*>(next_command.data()),next_command.size()},raw);
    expect(next_size.has_value(),"next authenticated server notification");
    reply(std::span{raw}.first(*next_size));
    expect(driver.receive_one(1,5,raw,scratch)==I::admitted,"next notification after the catalog");
    const auto next_result=driver.take(1,5,Type::command,assembled,text);
    expect(next_result.status==SessionGateOutput::application&&
        std::string_view(reinterpret_cast<const char*>(text.data()),next_result.size)==next_command&&driver.ready(),
        "ordinary notifications continue after the oversized catalog");
    expect_command_ack(3);

    // Reproduce the observed lexical failure class using synthetic
    // fields. No live payload is available. The authenticated notification
    // must not abort the session or become a tracked response.
    const std::string_view client_info="notifyclientinfo clid=7 cid=401 client_away_message";
    const auto info_size=seal_encrypted_packet(server,Direction::server_to_client,
        Header{4,0,Type::command,0},Sequence{4,0},
        {reinterpret_cast<const std::uint8_t*>(client_info.data()),client_info.size()},raw);
    expect(info_size.has_value(),"client info fixture");
    reply(std::span{raw}.first(*info_size));
    expect(driver.receive_one(1,5,raw,scratch)==I::admitted,"client info admitted");
    const auto info_result=driver.take(1,5,Type::command,assembled,text);
    expect(info_result.status==SessionGateOutput::application&&info_result.response&&
        info_result.response->kind==ResponseInput::unrelated&&driver.ready(),
        "observed client info dialect cannot poison authenticated session or complete request");
    expect_command_ack(4);
    std::cout<<"TeaSpeak notifyclientinfo lexical compatibility: local authenticated fixture PASS\n";

    struct VoiceReceipt {
        unsigned authenticated=0,cleartext=0;
        static bool consume(void* context,const IncomingVoiceView& voice,VoicePacketProtection protection) noexcept
        {
            auto& counters=*static_cast<VoiceReceipt*>(context);
            if(voice.sender_id!=9||voice.voice_id!=31||voice.codec!=VoiceCodec::opus_music||
                voice.whisper||voice.audio.size()!=2||voice.audio[0]!=0xf8)return false;
            if(protection==VoicePacketProtection::authenticated)++counters.authenticated;
            else ++counters.cleartext;
            return true;
        }
    } voice_receipt;
    IncomingVoiceSink voice_sink{&voice_receipt,VoiceReceipt::consume};
    const std::array<std::uint8_t,7> voice_payload{0,31,0,9,5,0xf8,0xff};
    const auto voice_size=seal_encrypted_packet(server,Direction::server_to_client,
        Header{0,0,Type::voice,0},Sequence{0,0},voice_payload,raw);
    expect(voice_size.has_value(),"authenticated voice fixture");
    const auto voice_wire=raw;
    const auto send_voice=[&]{reply(std::span{voice_wire}.first(*voice_size));};
    send_voice();
    expect(driver.receive_one(1,5,raw,scratch)==I::ignored,"voice ignored without a sink");
    send_voice();
    expect(driver.receive_one(1,5,raw,scratch,voice_sink)==I::voice&&voice_receipt.authenticated==1,
        "authenticated Opus payload reaches the opt-in receiver");
    send_voice();
    expect(driver.receive_one(1,5,raw,scratch,voice_sink)==I::ignored&&voice_receipt.authenticated==1,
        "authenticated voice replay is excluded");
    const auto plain_voice_size=seal_plain_packet(server,Direction::server_to_client,
        Header{1,0,Type::voice,static_cast<std::uint8_t>(Flag::unencrypted)},voice_payload,raw);
    expect(plain_voice_size.has_value(),"cleartext voice fixture");
    const auto plain_voice_wire=raw;
    reply(std::span{plain_voice_wire}.first(*plain_voice_size));
    expect(driver.receive_one(1,5,raw,scratch,voice_sink)==I::ignored&&voice_receipt.cleartext==0,
        "cleartext voice requires explicit opt-in");
    voice_sink.allow_cleartext=true;
    reply(std::span{plain_voice_wire}.first(*plain_voice_size));
    expect(driver.receive_one(1,5,raw,scratch,voice_sink)==I::voice&&voice_receipt.cleartext==1&&driver.ready(),
        "cleartext voice remains distinguishable from authenticated voice");

    bootstrap_ack(1);
    expect(driver.receive_one(1,5,raw,scratch)==I::ignored&&driver.ready(),
        "no bootstrap fallback after confirmation");
    expect(driver.close(1)&&driver.attempt()==0,"close modern endpoint");
    expect(driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0&&driver.attempt()==3&&
        driver.stage_clientek(3,100,200,ek),"new staged attempt");
    const std::array<std::uint8_t,1> unrelated{42};
    expect(driver.bootstrap_send(unrelated).state==S::invalid&&
        driver.poll_clientek(2,100)==ReliablePoll::failed&&driver.attempt()==3,
        "exclusive stage and stale poll isolation");
    expect(driver.poll_clientek(3,200)==ReliablePoll::failed&&driver.fd()==-1&&
        !driver.clientek_schedule(3,200),"expired driver stage closes transport");
    expect(driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0&&driver.attempt()==4&&
        driver.stage_clientek(4,201,300,ek),"reopen has no old acceptance");
    driver.close_bootstrap();
    expect(!driver.clientek_schedule(4,201)&&driver.attempt()==0,"close clears staged exchange");
}
void owned_pending_handoff()
{
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    expect(peer.fd>=0,"owned pending peer");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"owned pending bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"owned pending address");
    std::array<char,64> body{};
    UdpCommandDriver<2,2> driver(body);
    const auto* endpoint=reinterpret_cast<const sockaddr*>(&address);
    const std::array<std::uint8_t,10> alpha{},beta{};
    const std::array<std::uint8_t,20> shared{};
    const std::string_view init="clientinit client_nickname=bot";
    unsigned calls=0;
    const auto prepare=[&](PendingSessionKeys& keys) noexcept {
        ++calls;return keys.initialize(alpha,beta,shared);
    };
    expect(driver.open(endpoint,len)==0&&driver.attempt()==1,"owned first attempt");
    expect(!driver.prepare_pending(2,prepare)&&calls==0,"stale prepare does not invoke callback");
    expect(!driver.prepare_pending(1,[&](PendingSessionKeys& keys) noexcept {
        (void)prepare(keys);return false;
    })&&calls==1,"failed preparation discards initialized keys");
    const std::array<std::uint8_t,54> modern_beta{};
    const std::array<std::uint8_t,64> modern_shared{};
    expect(!driver.prepare_pending(1,[&](PendingSessionKeys& keys) noexcept {
        return keys.initialize(alpha,modern_beta,modern_shared);
    })&&!driver.activate_prepared(1,0,100,init),"generic preparation rejects modern inputs");
    expect(!driver.activate_prepared(1,0,100,init)&&driver.prepare_pending(1,prepare)&&
        !driver.prepare_pending(1,prepare)&&calls==2,"prepare once per live pending state");
    PendingSessionKeys external;
    expect(external.initialize(alpha,beta,shared)&&
        !driver.begin_pending(external,false,0,100,init)&&external.ready()&&
        !driver.begin_trusted(ClientHandshakeMode::legacy,0,100,alpha,beta,shared,init)&&
        !driver.stage_clientek(1,0,100,"clientek ek=AAAA proof=AQ==")&&
        driver.bootstrap_send(alpha).state==UdpSocket::State::invalid,
        "owned legacy preparation excludes external handoff and clientek");
    driver.close_bootstrap();
    expect(driver.open(endpoint,len)==0&&driver.attempt()==2&&
        !driver.activate_prepared(1,0,100,init)&&!driver.activate_prepared(2,0,100,init),
        "closed attempt keys cannot survive reopen");
    expect(driver.prepare_pending(2,prepare)&&driver.activate_prepared(2,0,100,init)==1&&
        !driver.activate_prepared(2,0,100,init)&&!driver.ready(),
        "fresh owned keys consumed once, confirmation still required");
    expect(driver.close(1),"owned session close");
}
void loopback_command_session()
{
    using I=UdpCommandInput;using P=ReliablePoll;using O=SessionGateOutput;
    Fd peer{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,IPPROTO_UDP)};
    Fd other{socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,IPPROTO_UDP)};
    expect(peer.fd>=0&&other.fd>=0,"socket fixture");
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    expect(bind(peer.fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0,"loopback bind");
    socklen_t len=sizeof(address);
    expect(getsockname(peer.fd,reinterpret_cast<sockaddr*>(&address),&len)==0,"bound address");
    std::array<char,64> body{};
    UdpCommandDriver<2,2> driver(body);
    expect(driver.open(reinterpret_cast<const sockaddr*>(&address),len)==0,"open selected endpoint");
    const int fd=driver.fd();
    const std::array<std::uint8_t,1> bootstrap{42};
    expect(driver.bootstrap_send(bootstrap).state==UdpSocket::State::ok,"same-socket bootstrap");
    readable(peer.fd);
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    sockaddr_in client{};socklen_t client_len=sizeof(client);
    expect(recvfrom(peer.fd,raw.data(),raw.size(),0,reinterpret_cast<sockaddr*>(&client),&client_len)==1&&
        raw[0]==42,"capture local endpoint");
    const auto reply=[&](int from,std::span<const std::uint8_t> bytes){
        expect(sendto(from,bytes.data(),bytes.size(),0,reinterpret_cast<sockaddr*>(&client),client_len)==
            static_cast<ssize_t>(bytes.size()),"peer reply");
    };
    reply(peer.fd,bootstrap);readable(fd);
    expect(driver.bootstrap_receive(raw).size==1&&raw[0]==42,"bootstrap receive");
    std::array<std::uint8_t,10> alpha{},beta{};
    std::array<std::uint8_t,20> shared{};
    CryptoMaterial server;
    PendingSessionKeys keys;
    expect(server.initialize(alpha,beta,shared)&&keys.initialize(alpha,beta,shared)&&
        !keys.initialize(alpha,beta,shared)&&
        driver.begin_pending(keys,false,0,100,"clientinit client_nickname=bot")==1&&
        !keys.ready()&&driver.fd()==fd,"one-shot pending handoff on same socket");
    expect(!driver.begin_pending(keys,false,0,100,"clientinit client_nickname=bot"),
        "cannot consume keys twice");
    expect(driver.bootstrap_send(bootstrap).state==UdpSocket::State::invalid&&
        driver.bootstrap_receive(raw).state==UdpSocket::State::invalid,"bootstrap closed");
    const auto pending=driver.schedule(1,0);
    expect(pending&&pending->write_interest&&pending->deadline_ms==100,"pending init readiness");
    std::optional<Header> receipt;
    expect(driver.poll_send(1,1,&receipt)==P::sent&&receipt&&
        receipt->type==Type::command&&receipt->packet_id==1,"clientinit kernel send receipt");
    expect(driver.poll_send(1,1,&receipt)==P::wait&&!receipt,"no stale receipt on wait");
    const auto waiting=driver.schedule(1,1);
    expect(waiting&&!waiting->write_interest&&waiting->deadline_ms==100,"handshake timer without write");
    readable(peer.fd);
    const auto init=recv(peer.fd,raw.data(),raw.size(),0);
    expect(init>0,"init datagram");
    const auto opened=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{raw}.first(static_cast<std::size_t>(init)),scratch);
    expect(opened&&opened->header.type==Type::command&&opened->header.packet_id==1,"clientinit wire");
    const std::string_view confirm="initserver aclid=7";
    const auto n=seal_encrypted_packet(server,Direction::server_to_client,Header{0,0,Type::command,0},
        Sequence{0,0},{reinterpret_cast<const std::uint8_t*>(confirm.data()),confirm.size()},raw);
    expect(n.has_value(),"confirmation wire");
    const auto wire=std::span<const std::uint8_t>(raw).first(*n);
    reply(other.fd,wire);
    auto forged=raw;forged[0]^=1;reply(peer.fd,std::span{forged}.first(*n));
    reply(peer.fd,wire);readable(fd);
    std::array<std::uint8_t,receive_buffer_limit+1> overlap{};
    expect(driver.receive_one(1,2,raw,raw)==I::invalid&&
        driver.receive_one(1,2,std::span{overlap}.first(receive_buffer_limit),
            std::span{overlap}.subspan(1))==I::invalid,"overlapping storage rejected before receive");
    expect(driver.receive_one(1,2,std::span{raw}.first(1),scratch)==I::invalid&&
        driver.receive_one(1,2,raw,scratch)==I::ignored&&!driver.ready(),"wrong endpoint and forged tag");
    readable(fd);
    expect(driver.receive_one(1,3,raw,scratch)==I::admitted&&
        driver.receive_one(1,3,raw,scratch)==I::would_block,"one selected authenticated input");
    std::array<std::uint8_t,CommandAssembly::message_capacity+command_text_limit> output{};
    auto assembled=std::span{output}.first(CommandAssembly::message_capacity);
    auto text=std::span{output}.last(command_text_limit);
    expect(driver.take(1,3,Type::command,assembled,std::span{output}.first(command_text_limit)).status==
        O::invalid&&!driver.ready(),"overlap must not consume confirmation");
    expect(driver.take(1,3,Type::command,assembled,text).status==O::confirmed&&driver.ready()&&
        driver.poll_send(1,3,&receipt)==P::sent&&receipt&&receipt->type==Type::ack&&
        receipt->client_id==7,"confirmation and outgoing ACK receipt");
    const auto retry=driver.schedule(1,3);
    const auto due=driver.schedule(1,1001);
    expect(retry&&!retry->write_interest&&retry->deadline_ms==1001&&
        due&&due->write_interest&&due->deadline_ms==30001,"retry readiness and hard expiry");
    expect(!driver.schedule(2,3),"stale schedule");
    readable(peer.fd);
    const auto ack=recv(peer.fd,raw.data(),raw.size(),0);
    expect(ack>0,"ack datagram");
    const auto ack_view=open_encrypted_packet(server,Direction::client_to_server,0,
        std::span{raw}.first(static_cast<std::size_t>(ack)),scratch);
    expect(ack_view&&ack_view->header.type==Type::ack&&ack_view->header.client_id==7&&
        read_be16(scratch.data())==0,"ACK wire");
    expect(!driver.close(2)&&driver.fd()==fd&&driver.receive_one(2,4,raw,scratch)==I::stale,"stale epoch");
    std::array<std::uint8_t,receive_buffer_limit+1> large{};reply(peer.fd,large);readable(fd);
    expect(driver.receive_one(1,4,raw,scratch)==I::ignored&&driver.ready(),"oversized datagram discarded");
    expect(driver.receive_one(1,30003,raw,scratch)==I::failed&&driver.fd()==-1&&!driver.ready(),"idle closes endpoint");
}
}
int main(int argc,char** argv){try{
#ifdef MSSV_TEST_OWNED_FFMPEG
if(argc==3&&std::string_view(argv[2])=="--shared-media"){shared_authenticated_media_reconnect(argv[1]);return 0;}
if((argc==3||argc==4)&&std::string_view(argv[2])=="--daemon-autoplay"){
    const char* decoder=argc==4?argv[3]:"/usr/bin/ffmpeg";
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::wav,true);
    std::cout<<"Native daemon clientinit: private fields, identity offset and channel proof PASS\n";
    native_daemon_autoplay(argv[1],decoder,false);
    std::cout<<"Native daemon autoplay: ordered events, 20 decoded packets and wrong-channel denial PASS\n";
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::mp3);
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::http);
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::radio);
    std::cout<<"Native daemon sources: local WAV, local MP3, HTTP and open radio stream decoded PASS\n";
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::wav,true,true);
    std::cout<<"Native daemon multi-profile: distinct identities, nicknames, channels and selected FFmpeg PASS\n";
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::wav,true,true,true);
    std::cout<<"Native daemon duplicate endpoint identity rejected before readiness PASS\n";
    return 0;
}
#ifdef MSSV_TEST_DAEMON_HTTPS
if((argc==3||argc==4)&&std::string_view(argv[2])=="--daemon-https"){
    const char* decoder=argc==4?argv[3]:"/usr/bin/ffmpeg";
    std::signal(SIGPIPE,SIG_IGN);
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::https);
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::https_wrong_name);
    native_daemon_autoplay(argv[1],decoder,true,DaemonSource::https_untrusted);
    std::cout<<"Native daemon HTTPS: decoded Opus, wrong hostname and untrusted CA rejected PASS\n";
    return 0;
}
#endif
#endif
if(argc>2)return 2;
if(argc==2&&std::string_view(argv[1])=="--receipt"){loopback_command_session();std::cout<<"UDP send receipt tests: ok\n";return 0;}
if(argc==2&&std::string_view(argv[1])=="--owner"){owned_connection_confirmation(nullptr);std::cout<<"owned connection receipt tests: ok\n";return 0;}

shared_playback_probe_epochs();shared_guarded_playback_bindings();loopback_init_exchange();loopback_init_exchange(1);loopback_init_exchange(2);loopback_init_exchange(3);loopback_init_exchange(4);loopback_init_exchange(5);loopback_init_exchange(6);loopback_init_exchange(7);loopback_init_exchange(8);loopback_init_exchange(9);loopback_init_exchange(10);loopback_init_exchange(11);loopback_init_exchange(12);stale_init_after_reopen();owned_connection_lifecycle();owned_connection_confirmation(argc==2?argv[1]:nullptr);owned_reconnect_lifecycle();native_bot_registry_lifecycle();native_bot_catalog_projection();native_bot_json_projection();native_bot_route_parsing();native_api_authentication();native_bot_read_api_dispatch();native_http_read_framing();native_http_response_framing();native_http_local_connection();native_http_local_pool();shared_connection_poll_set();unavailable_modern_backend();staged_clientek();modern_transport_handoff();owned_pending_handoff();loopback_command_session();std::cout<<"mssv UDP command driver tests: ok\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
