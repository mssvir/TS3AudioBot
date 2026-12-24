// Licensed under the Open Software License v. 3.0.
#include "endpoint_trust.h"
#include "mssv/ts_playback_voice_sink.h"
#include "mssv/playback_track_owner.h"
#include "mssv/ts_runtime_poll.h"
#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <filesystem>
#include <iostream>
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
using Sink = PlaybackVoiceSink<Queue::PollSet>;
using Clock = InitState::Clock;
constexpr auto probe_interval=12s;
constexpr std::uint64_t probe_token=1;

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
    std::optional<std::string_view> read()
    {
        if(!std::cin.getline(bytes.data(),static_cast<std::streamsize>(bytes.size())) ||
            std::cin.eof() || std::cin.gcount()<2) return std::nullopt;
        const std::string_view value(bytes.data(),static_cast<std::size_t>(std::cin.gcount()-1));
        if(value.find('\0')!=std::string_view::npos || value.find('\r')!=std::string_view::npos)
            return std::nullopt;
        return value;
    }
};

bool local_file(const char* path)
{
    if(path[0]!='/') return false;
    std::error_code error;
    return std::filesystem::is_regular_file(path,error);
}

std::uint64_t nanos(Clock::time_point now)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        now.time_since_epoch()).count());
}

struct PlaybackProbe {
    std::uint16_t client_id=0;
    bool pending=false;

    static bool receive(void* context,Type,const CommandSessionMessage& message,std::string_view wire) noexcept
    {
        auto& probe=*static_cast<PlaybackProbe*>(context);
        if(message.status==SessionGateOutput::confirmed){
            if(const auto server=parse_initserver(wire)) probe.client_id=server->client_id;
        }
        if(message.response&&message.response->kind==ResponseInput::completed&&message.response->request&&
            message.response->request->token==probe_token) probe.pending=false;
        return true;
    }
};

const char* play(Queue::PollSet& set, OwnedReconnect<>& connection, ConnectionPollHandle handle,
    const char* ffmpeg, const char* input, EndpointTrust* trust)
{
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    NativePlaybackSession media(2,64000);
    Reactor reactor;
    PlaybackTrackOwner<NativePlaybackSession,Reactor,Sink> track(media,reactor);
    RuntimePoll<Queue,Reactor> runtime;
    Queue queue(set);
    PlaybackProbe probe;
    Clock::time_point next_probe{};
    std::array<char,normal_outgoing_limit> probe_wire{};
    bool produced=false;
    std::uint64_t voice_sent=0;
    auto deadline=Clock::now()+30s;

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
                    if(track.token()){
                        if(event.io->datagram_sent){
                            if(!event.io->transmitted_header)return "transport_receipt_missing";
                            if(event.io->transmitted_header->type==Type::voice)++voice_sent;
                        }
                        (void)track.notify_after_send(item,event);
                    }
                    break;
                case Kind::command: {
                    const auto messages=queue.drain_commands(item,8,assembled,text,&PlaybackProbe::receive,&probe);
                    if(messages.status==Queue::DrainStatus::failed||messages.status==Queue::DrainStatus::invalid)
                        return "command_failed";
                    break;
                }
                case Kind::confirm: {
                    const auto confirmed_at=Clock::now();
                    if(track.token()||!probe.client_id||!set.confirm(handle,item.plan.epoch,confirmed_at)) return "confirm_failed";
                    if(trust&&!trust->confirm()) return "server_trust_save_failed";
                    const char* args[]={"-hide_banner","-nostdin","-loglevel","error","-threads","1",
                        "-protocol_whitelist","file,pipe","-i",input,"-map","0:a:0","-vn","-ac","2",
                        "-ar","48000","-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"};
                    using Start=decltype(track)::Start;
                    const auto started=track.start(ffmpeg,args,static_cast<std::uint32_t>(std::size(args)),0,
                        set,handle,item.plan.epoch,connection.transport_attempt(),VoiceCodec::opus_music);
                    if(started==Start::cleanup_failed) return "decoder_cleanup_failed";
                    if(started==Start::attach_failed) return "playback_attach_failed";
                    if(started!=Start::started) return "decoder_start_failed";
                    next_probe=confirmed_at+probe_interval;
                    deadline=Clock::now()+5min;
                    std::cout<<"session_confirmed\n"<<std::flush;
                    break;
                }
                default:
                    return "connection_failed";
                }
            }
            const auto token=track.token();
            if(!token) continue;
            const auto now=Clock::now();
            const auto before=reactor.outcome(*token);
            if(before&&before->state!=Reactor::State::completed&&!probe.pending&&now>=next_probe){
                // A read-only query on the existing authenticated command lane
                // gives a quiet peer an opportunity to send a fresh EAX ACK or
                // reply. The transport's existing idle timeout still applies.
                const auto plan=set.snapshot(handle,now);
                if(!plan||!plan->transport) return "transport_failed";
                if(!plan->transport->write_interest){
                    const auto client_id=std::to_string(probe.client_id);
                    const std::array<CommandField,1> fields{{{"clid",client_id}}};
                    const auto request=set.request(handle,plan->epoch,plan->transport->attempt,now,
                        "clientinfo",fields,probe_token,ConnectionClock::idle_timeout_ms,probe_wire);
                    if(request.status==TrackedSendStatus::staged){
                        probe.pending=true;
                        next_probe=now+probe_interval;
                    }else if(request.status!=TrackedSendStatus::busy) return "session_probe_failed";
                }
            }
            if(!reactor.run_ready(nanos(now))) return "playback_clock_failed";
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
                    std::cout<<"audio_staged="<<playout->accepted_packets
                             <<" udp_voice_sent="<<voice_sent<<'\n'<<std::flush;
                    return nullptr;
                }
            }
        }
        return stopping?"interrupted":"deadline_expired";
    };

    const auto error=run();
    // No further transport poll occurs after retirement, including error
    // paths. main closes the same logical connection before returning.
    using Stop=decltype(track)::Stop;
    const auto stopped=track.stop();
    if(stopped==Stop::cleanup_failed) return "decoder_cleanup_failed";
    if(stopped==Stop::retirement_failed&&!error) return "track_retirement_failed";
    return error;
}

void usage(std::ostream& out)
{
    out<<"Usage: mssv_native_playback_client <IPv4> <port> <legacy|modern> <absolute-ffmpeg> <absolute-audio-file>\n"
        <<"Optional: --trust-dir <absolute-private-directory> to remember the key per IP and port.\n"
        <<"Read three LF-terminated lines on private stdin: identity, hex server pin, escaped clientinit.\n"
        <<"With --trust-dir, use - for the pin line. Verify the destination before first use.\n";
}
} // namespace

int main(int argc,char** argv)
{
    if(argc==2&&std::string_view(argv[1])=="--help"){usage(std::cout);return 0;}
    const bool use_trust=argc==8&&std::string_view(argv[6])=="--trust-dir";
    if(argc!=6&&!use_trust){usage(std::cerr);return 2;}
    sockaddr_in peer{};
    peer.sin_family=AF_INET;
    const std::string_view port=argv[2], profile=argv[3];
    unsigned port_value=0;
    const auto parsed=std::from_chars(port.data(),port.data()+port.size(),port_value);
    if(parsed.ec!=std::errc{}||parsed.ptr!=port.data()+port.size()||port_value==0||port_value>65535||
        inet_pton(AF_INET,argv[1],&peer.sin_addr)!=1||(profile!="legacy"&&profile!="modern")||
        !local_file(argv[4])||!local_file(argv[5])){std::cerr<<"invalid_arguments\n";return 2;}
    peer.sin_port=htons(static_cast<std::uint16_t>(port_value));
    if(std::signal(SIGINT,request_stop)==SIG_ERR||std::signal(SIGTERM,request_stop)==SIG_ERR)
        return 2;

    InputLine<512> identity_line;
    InputLine<130> pin_line;
    InputLine<normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> init_line;
    const auto encoded=identity_line.read();
    const auto pin_text=pin_line.read();
    const auto init=init_line.read();
    Identity identity;
    IdentityOffsets offsets{};
    PublicPoint pin{};
    if(!encoded||!pin_text||!init||!identity.import_identity_string(*encoded,offsets)||
        !(use_trust?*pin_text=="-":decode_server_pin(*pin_text,pin))){std::cerr<<"invalid_private_input\n";return 2;}
    identity_line.clear();
    const auto unix_seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if(unix_seconds<0||static_cast<std::uint64_t>(unix_seconds)>std::numeric_limits<std::uint32_t>::max())
        return 2;

    std::array<char,command_text_limit> response{};
    std::optional<EndpointTrust> trust;
    std::optional<OwnedConnection<>> owner;
    if(use_trust){
        std::array<char,INET_ADDRSTRLEN> address{};
        if(!inet_ntop(AF_INET,&peer.sin_addr,address.data(),address.size()))return 2;
        trust.emplace(argv[7],std::string(address.data())+'_'+std::to_string(port_value));
        if(!trust->ready()){std::cerr<<"server_trust_store_unavailable\n";return 2;}
        owner.emplace(identity,response,ServerKeyVerifier{EndpointTrust::accept,&*trust});
    }else{
        owner.emplace(identity,pin,response);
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
    if(!started){std::cerr<<"connection_start_failed\n";return 1;}

    const auto error=play(set,connection,*handle,argv[4],argv[5],trust?&*trust:nullptr);
    (void)set.stop(*handle,connection.epoch());
    OPENSSL_cleanse(response.data(),response.size());
    if(error){std::cerr<<(trust&&trust->mismatch()?"server_public_key_changed":error)<<'\n';return 1;}
    std::cout<<"playback_complete\n";
    return 0;
}
