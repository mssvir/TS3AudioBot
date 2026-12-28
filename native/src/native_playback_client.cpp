// Licensed under the Open Software License v. 3.0.
#include "endpoint_trust.h"
#include "test_identity_store.h"
#include "mssv/ts_playback_bindings.h"
#include "mssv/ts_runtime_poll.h"
#include "mssv/ts_client_commands.h"
#include "mssv/ts_playback_probe.h"
#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <sys/stat.h>
#include <limits>
#include <openssl/crypto.h>
#include <string>
#include <string_view>

namespace {
using namespace mssv;
using namespace mssv::ts;
using namespace std::chrono_literals;
using Queue = ConnectionWorkQueue<1,1,1>;
using Reactor = PlaybackReactor<NativePlaybackSession,1>;
using Bindings = PlaybackBindings<Queue::PollSet,Reactor>;
using Clock = InitState::Clock;
constexpr auto probe_interval=12s;

volatile std::sig_atomic_t stopping = 0;
void request_stop(int) { stopping = 1; }

template<std::size_t Capacity>
struct InputLine {
    std::array<char,Capacity+1> bytes{};
    InputLine() = default;
    InputLine(const InputLine&) = delete;
    InputLine& operator=(const InputLine&) = delete;
    ~InputLine() { clear(); }
    void clear() noexcept { OPENSSL_cleanse(bytes.data(),bytes.size()); }
    std::optional<std::string_view> read(bool allow_empty=false)
    {
        // A bounded LF-terminated input; do not retain an incomplete
        // line or accept CR/NUL. Avoid the newer libstdc++ iostream ABI.
        std::size_t size=0;
        for(;;){
            const int ch=std::fgetc(stdin);
            if(ch=='\n'){
                if(!size&&!allow_empty)return std::nullopt;
                bytes[size]='\0';
                return std::string_view(bytes.data(),size);
            }
            if(ch==EOF||ch=='\r'||ch==0||size==Capacity)return std::nullopt;
            bytes[size++]=static_cast<char>(ch);
        }
    }
};

bool local_file(const char* path)
{
    if(path[0]!='/') return false;
    struct stat info{};
    return ::stat(path,&info)==0&&S_ISREG(info.st_mode);
}

std::uint64_t nanos(Clock::time_point now)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        now.time_since_epoch()).count());
}

const char* play(Queue::PollSet& set, OwnedReconnect<>& connection, ConnectionPollHandle handle,
    const char* ffmpeg, const char* input, EndpointTrust* trust,
    std::uint64_t expected_channel,std::string_view uid)
{
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    NativePlaybackSession media(2,64000);
    Reactor reactor;
    RuntimePoll<Queue,Reactor> runtime;
    Queue queue(set);
    std::optional<Reactor::Token> token;
    PlaybackProbe probe;
    const auto attempt=connection.transport_attempt();
    if(!probe.begin_attempt(handle,connection.epoch(),attempt,expected_channel,uid))
        return "channel_guard_start_failed";
    Bindings bindings(set,reactor);
    Clock::time_point next_probe{};
    std::array<char,normal_outgoing_limit> probe_wire{};
    bool produced=false,confirmed=false;
    std::uint64_t voice_sent=0;
    auto deadline=Clock::now()+30s;

    const auto start_media=[&](const OwnedReconnectPlan& plan) -> const char* {
        if(!plan.transport||plan.phase!=ReconnectPhase::connected||
            (expected_channel&&!probe.guard().permits(plan.epoch)))return "channel_not_verified";
        const char* args[]={"-hide_banner","-nostdin","-loglevel","error","-threads","1",
            "-protocol_whitelist","file,pipe","-i",input,"-map","0:a:0","-vn","-ac","2",
            "-ar","48000","-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"};
        if(media.start(ffmpeg,args,static_cast<std::uint32_t>(std::size(args))).status!=MSSV_SESSION_STARTED)
            return "decoder_start_failed";
        const auto now=Clock::now();
        token=expected_channel?bindings.attach(handle,plan.epoch,plan.transport->attempt,now,
            media,VoiceCodec::opus_music,probe.guard()):
            bindings.attach_compatibility(handle,plan.epoch,plan.transport->attempt,now,media,VoiceCodec::opus_music);
        if(!token)return "playback_attach_failed";
        deadline=Clock::now()+5min;
        return nullptr;
    };
    const auto run=[&]() -> const char* {
        using Kind=ConnectionDispatchKind;
        using Step=OwnedHandshakeStep;
        while(!stopping&&Clock::now()<deadline){
            const auto round=runtime.run_once(queue,reactor,nanos(Clock::now()),100,1024,raw,scratch);
            if(round.error==EINTR) continue;
            if(round.error) return "poll_failed";
            for(std::size_t i=0;i<round.completed.count;++i){
                const auto& job=round.completed.items[i];
                if(!job.released||job.state!=WorkerCompletionState::finished||!job.step||
                    *job.step==Step::failed||*job.step==Step::invalid||*job.step==Step::stale)
                    return "handshake_work_failed";
            }
            if(round.count){
                const auto& item=round.polled.items[0];
                const auto& event=round.dispatched[0].connection;
                switch(event.kind){
                case Kind::idle:
                case Kind::work:
                    break;
                case Kind::io:
                    if(!event.io||event.io->step==Step::failed||event.io->step==Step::invalid)
                        return "transport_failed";
                    if(token){
                        if(event.io->datagram_sent){
                            if(!event.io->transmitted_header)return "transport_receipt_missing";
                            if(event.io->transmitted_header->type==Type::voice)++voice_sent;
                        }
                        (void)bindings.notify_after_send(item,event);
                    }
                    break;
                case Kind::command: {
                    auto context=probe.context(item);
                    const auto messages=queue.drain_commands(item,8,assembled,text,&PlaybackProbe::receive,&context);
                    if(messages.status==Queue::DrainStatus::stopped)return "channel_authorization_revoked";
                    if(messages.status==Queue::DrainStatus::failed||messages.status==Queue::DrainStatus::invalid)
                        return "command_failed";
                    if(expected_channel&&messages.status==Queue::DrainStatus::budget_exhausted)continue;
                    break;
                }
                case Kind::confirm: {
                    const auto confirmed_at=Clock::now();
                    if(confirmed||!probe.confirm(item)||!set.confirm(handle,item.plan.epoch,confirmed_at)) return "confirm_failed";
                    if(trust&&!trust->confirm()) return "server_trust_save_failed";
                    confirmed=true;
                    if(expected_channel){
                        next_probe=confirmed_at;
                    }else{
                        const auto plan=set.snapshot(handle,confirmed_at);
                        if(!plan)return "transport_failed";
                        if(const auto error=start_media(*plan))return error;
                        next_probe=confirmed_at+probe_interval;
                    }
                    std::puts("session_confirmed");
                    std::fflush(stdout);
                    break;
                }
                default:
                    return "connection_failed";
                }
            }
            if(!confirmed)continue;
            const auto now=Clock::now();
            const auto current=set.snapshot(handle,now);
            if(!current||!current->transport||!probe.matches(handle,current->epoch,current->transport->attempt)||
                current->phase!=ReconnectPhase::connected)return "transport_failed";
            // Do not stage media while admitted commands still await policy
            // evaluation. The owner exits without another poll on revocation.
            if(expected_channel&&(current->transport->normal_command||current->transport->low_command))continue;
            if(expected_channel&&probe.guard().state()==ChannelPlaybackState::revoked)
                return "channel_authorization_revoked";
            if(!token&&expected_channel&&probe.guard().permits(current->epoch)&&
                !current->transport->write_interest){
                if(const auto error=start_media(*current))return error;
                std::puts("channel_snapshot_verified");std::fflush(stdout);
            }
            const auto before=token?reactor.outcome(*token):std::nullopt;
            if((!token||(before&&before->state!=Reactor::State::completed))&&!probe.pending()&&now>=next_probe){
                // A read-only query on the existing authenticated command lane
                // gives a quiet peer an opportunity to send a fresh EAX ACK or
                // reply. The transport's existing idle timeout still applies.
                const auto plan=set.snapshot(handle,now);
                if(!plan||!plan->transport) return "transport_failed";
                if(!plan->transport->write_interest){
                    const auto status=probe.request(set,*plan,now,probe_wire);
                    if(status==TrackedSendStatus::staged)next_probe=now+probe_interval;
                    else if(status!=TrackedSendStatus::busy)return "session_probe_failed";
                }
            }
            if(!token)continue;
            if(expected_channel&&!probe.guard().permits(probe.epoch()))return "channel_authorization_revoked";
            if(!bindings.run_ready(nanos(now),now)) return "playback_clock_failed";
            const auto outcome=reactor.outcome(*token);
            if(!outcome||outcome->state==Reactor::State::failed||outcome->state==Reactor::State::idle)
                return "playback_failed";
            if(outcome->player_step.action==NativePlaybackSession::Action::packet) produced=true;
            if(outcome->state==Reactor::State::completed){
                const auto plan=set.snapshot(handle,Clock::now());
                if(!plan||!plan->transport) return "transport_failed";
                if(!plan->transport->write_interest){
                    if(!produced)return "empty_audio";
                    const auto playout=reactor.playout(*token);
                    if(!playout||!voice_sent||playout->accepted_packets!=voice_sent)
                        return "transport_audio_count_mismatch";
                    std::printf("audio_staged=%llu udp_voice_sent=%llu\n",
                        static_cast<unsigned long long>(playout->accepted_packets),
                        static_cast<unsigned long long>(voice_sent));
                    std::fflush(stdout);
                    return nullptr;
                }
            }
        }
        return stopping?"interrupted":"deadline_expired";
    };

    const auto error=run();
    bool retired=true;
    if(token){
        retired=bindings.retire(handle,*token,Clock::now());
        if(!retired)(void)bindings.detach(handle,*token);
    }
    (void)probe.close(handle,probe.epoch(),attempt);
    // Close the matching transport before decoder cleanup; no further UDP poll.
    (void)set.stop(handle,probe.epoch());
    if(media.stop(100,1000)!=0) return "decoder_cleanup_failed";
    if(!retired&&!error)return "track_retirement_failed";
    return error;
}

void usage(std::FILE* out)
{
    std::fputs("Usage: mssv_native_playback_client <IPv4> <port> <legacy|modern> <absolute-ffmpeg> <absolute-audio-file>\n"
        "Optional: --trust-dir <absolute-private-directory> to remember the key per IP and port.\n"
        "Read three LF-terminated lines on private stdin: identity, hex server pin, escaped clientinit.\n"
        "With --trust-dir, use - for the pin line. Verify the destination before first use.\n"
        "Optional: --verify-channel-id <approved numeric ID> requires an explicit pin; may follow --build-clientinit.\n"
        "No voice or decoder start before a correlated self-channel/UID snapshot in this mode.\n"
        "Alternatively --build-clientinit requires an explicit pin and seven more private stdin lines:\n"
        "nickname, version, platform, version signature, authorized channel, channel password hash, server password hash.\n"
        "Use an official identity with its valid offset, a coherent signed version tuple, and empty lines for absent passwords.\n"
        "Replace --build-clientinit with --generate-identity followed by --verify-channel-id <approved numeric ID>\n"
        "to create a fresh identity in memory and omit the first stdin line.\n"
        "Use --reuse-identity <absolute-private-directory> <bot-id> before --verify-channel-id\n"
        "to create or reload that bot's persistent identity with the same stdin format.\n",out);
}
} // namespace

int main(int argc,char** argv)
{
    if(argc==2&&std::string_view(argv[1])=="--help"){usage(stdout);return 0;}
    const bool use_trust=argc==8&&std::string_view(argv[6])=="--trust-dir";
    const bool generate_identity=argc>=7&&std::string_view(argv[6])=="--generate-identity";
    const bool reuse_identity=argc==11&&std::string_view(argv[6])=="--reuse-identity";
    const bool automatic_identity=generate_identity||reuse_identity;
    const bool build_init=automatic_identity||(argc>=7&&std::string_view(argv[6])=="--build-clientinit");
    const int guard_arg=reuse_identity?9:(build_init?7:6);
    const bool verify_channel=argc==guard_arg+2&&std::string_view(argv[guard_arg])=="--verify-channel-id";
    if((automatic_identity&&!verify_channel)||
        (argc!=6&&!use_trust&&!(build_init&&argc==7)&&!verify_channel)){
        usage(stderr);return 2;
    }
    std::uint64_t expected_channel=0;
    if(verify_channel){
        const std::string_view value=argv[guard_arg+1];
        const auto number=std::from_chars(value.data(),value.data()+value.size(),expected_channel);
        if(number.ec!=std::errc{}||number.ptr!=value.data()+value.size()||!expected_channel)return 2;
    }
    sockaddr_in peer{};
    peer.sin_family=AF_INET;
    const std::string_view port=argv[2], profile=argv[3];
    unsigned port_value=0;
    const auto parsed=std::from_chars(port.data(),port.data()+port.size(),port_value);
    if(parsed.ec!=std::errc{}||parsed.ptr!=port.data()+port.size()||port_value==0||port_value>65535||
        inet_pton(AF_INET,argv[1],&peer.sin_addr)!=1||(profile!="legacy"&&profile!="modern")||
        !local_file(argv[4])||!local_file(argv[5])){std::fputs("invalid_arguments\n",stderr);return 2;}
    peer.sin_port=htons(static_cast<std::uint16_t>(port_value));
    if(std::signal(SIGINT,request_stop)==SIG_ERR||std::signal(SIGTERM,request_stop)==SIG_ERR)
        return 2;

    InputLine<512> identity_line;
    InputLine<130> pin_line;
    InputLine<normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> init_line;
    const auto encoded=automatic_identity?std::nullopt:identity_line.read();
    const auto pin_text=pin_line.read();
    Identity identity;
    IdentityOffsets offsets{};
    PublicPoint pin{};
    if(!pin_text||!(use_trust?*pin_text=="-":decode_server_pin(*pin_text,pin))){
        std::fputs("invalid_private_input\n",stderr);return 2;
    }
    if(reuse_identity){
        if(open_test_identity(argv[7],argv[8],identity,offsets)==TestIdentityStatus::unavailable){
            std::fputs("identity_store_unavailable\n",stderr);return 2;
        }
    }else if(generate_identity){
        if(!identity.generate_with_default_security(offsets)){
            std::fputs("identity_generation_failed\n",stderr);return 2;
        }
    }else if(!encoded||(build_init&&encoded->find('V')==std::string_view::npos)||
        !identity.import_identity_string(*encoded,offsets)){
        std::fputs("invalid_private_input\n",stderr);return 2;
    }
    identity_line.clear();
    std::optional<std::string_view> init;
    if(build_init){
        InputLine<128> nickname,version,platform;
        InputLine<256> sign,channel;
        InputLine<64> channel_hash,server_hash;
        const auto n=nickname.read(),v=version.read(),p=platform.read(),s=sign.read(),c=channel.read(),
            ch=channel_hash.read(true),sh=server_hash.read(true);
        ClientUid uid{};
        const auto hash_shape=[](std::string_view h){
            if(h.empty())return true;
            if(h.size()!=28||h.back()!='=')return false;
            for(char x:h.substr(0,27))
                if(!((x>='A'&&x<='Z')||(x>='a'&&x<='z')||(x>='0'&&x<='9')||x=='+'||x=='/'))return false;
            return true;
        };
        if(!n||!v||!p||!s||!c||!ch||!sh||!hash_shape(*ch)||!hash_shape(*sh)||!identity.uid(uid)){
            std::fputs("invalid_clientinit_fields\n",stderr);return 2;
        }
        ClientInitFields fields{};
        fields.nickname=*n;fields.version=*v;fields.platform=*p;fields.version_sign=*s;
        fields.default_channel=*c;fields.default_channel_password_hash=*ch;fields.server_password_hash=*sh;
        fields.key_offset=offsets.valid;fields.hwid=std::string_view(uid.data(),uid.size());
        const auto count=build_clientinit_command(fields,std::span{init_line.bytes}.first(init_line.bytes.size()-1));
        OPENSSL_cleanse(uid.data(),uid.size());
        if(count)init=std::string_view(init_line.bytes.data(),*count);
    }else init=init_line.read();
    if(!init){std::fputs("invalid_clientinit\n",stderr);return 2;}
    const auto unix_seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if(unix_seconds<0||static_cast<std::uint64_t>(unix_seconds)>std::numeric_limits<std::uint32_t>::max())
        return 2;

    const bool modern_keepalive=profile=="modern";
    std::array<char,command_text_limit> response{};
    std::optional<EndpointTrust> trust;
    std::optional<OwnedConnection<>> owner;
    if(use_trust){
        std::array<char,INET_ADDRSTRLEN> address{};
        if(!inet_ntop(AF_INET,&peer.sin_addr,address.data(),address.size()))return 2;
        std::array<char,INET_ADDRSTRLEN+6> endpoint_name{};
        const int length=std::snprintf(endpoint_name.data(),endpoint_name.size(),"%s_%u",
            address.data(),port_value);
        if(length<=0||static_cast<std::size_t>(length)>=endpoint_name.size())return 2;
        trust.emplace(argv[7],std::string(endpoint_name.data(),static_cast<std::size_t>(length)));
        if(!trust->ready()){std::fputs("server_trust_store_unavailable\n",stderr);return 2;}
        owner.emplace(identity,response,ServerKeyVerifier{EndpointTrust::accept,&*trust},modern_keepalive);
    }else{
        owner.emplace(identity,pin,response,modern_keepalive);
    }
    OwnedReconnect<> connection(*owner,ReconnectConfig{});
    Queue::PollSet set;
    const auto handle=set.attach(connection);
    const auto now=Clock::now();
    const auto mode=profile=="legacy"?ClientHandshakeMode::legacy:ClientHandshakeMode::modern;
    const ReconnectLaunch launch{reinterpret_cast<const sockaddr*>(&peer),sizeof(peer),mode,
        static_cast<std::uint32_t>(unix_seconds),now+30s,*init};
    const bool started=handle&&connection.start(now,launch);
    init_line.clear();
    if(!started){std::fputs("connection_start_failed\n",stderr);return 1;}

    ClientUid self_uid{};
    if(expected_channel&&!identity.uid(self_uid)){
        (void)set.stop(*handle,connection.epoch());return 2;
    }
    const auto error=play(set,connection,*handle,argv[4],argv[5],trust?&*trust:nullptr,
        expected_channel,{self_uid.data(),self_uid.size()});
    OPENSSL_cleanse(self_uid.data(),self_uid.size());
    (void)set.stop(*handle,connection.epoch());
    OPENSSL_cleanse(response.data(),response.size());
    if(error){std::fprintf(stderr,"%s\n",trust&&trust->mismatch()?"server_public_key_changed":error);return 1;}
    std::puts("playback_complete");
    return 0;
}
