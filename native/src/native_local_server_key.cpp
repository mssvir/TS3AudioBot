// Licensed under the Open Software License v. 3.0.
#include "mssv/ts_owned_handshake_step.h"
#include "mssv/ts_command_assembly.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <limits>
#include <poll.h>
#include <string_view>

namespace {
using namespace mssv::ts;
using namespace std::chrono_literals;
using Clock=InitState::Clock;

struct ObservedKey {
    PublicPoint point;
    ClientHandshakeMode mode;
};

struct ClientEkObservation {
    ClientEkProof proof{};
    std::array<std::uint8_t,54> beta{};
    ModernSharedSecret shared{};
    ~ClientEkObservation(){OPENSSL_cleanse(shared.data(),shared.size());}
};

struct Observation {
    std::size_t init_sent=0,init_received=0,negotiation_received=0,last_size=0;
    std::size_t accepted=0,assembled=0;
    std::optional<std::uint32_t> init_error;
    const char* stage="before_init";
    const char* decode_stage="none";
    std::size_t command_size=0,omega_size=0,der_size=0;
    std::size_t license_blocks=0;
    bool proof_verified=false;
    bool shared_derived=false,clientek_sent=false,clientek_ack=false,clientek_encrypted_ack=false;
    std::size_t clientek_responses=0;
    bool compressed=false,terminal_null=false;
    int quicklz_status=-1,der_unused_bits=-1;
    int last_type=-1,last_flags=-1;

    void report() const noexcept
    {
        std::fprintf(stderr,"observer_stage=%s init_sent=%zu init_received=%zu negotiation_received=%zu last_size=%zu last_type=%d last_flags=%d accepted=%zu assembled=%zu\n",
            stage,init_sent,init_received,negotiation_received,last_size,last_type,last_flags,accepted,assembled);
        if(init_error)std::fprintf(stderr,"observer_init_error=%u\n",*init_error);
        if(assembled)std::fprintf(stderr,
            "observer_decode=%s command_bytes=%zu compressed=%d terminal_null=%d quicklz_status=%d omega_bytes=%zu der_bytes=%zu der_unused_bits=%d\n",
            decode_stage,command_size,compressed,terminal_null,quicklz_status,omega_size,der_size,der_unused_bits);
        if(proof_verified)std::fprintf(stderr,"observer_proof_verified=1 license_blocks=%zu\n",license_blocks);
        if(shared_derived||clientek_sent)std::fprintf(stderr,
            "observer_shared_derived=%d clientek_sent=%d clientek_bootstrap_ack=%d clientek_encrypted_ack=%d clientek_responses=%zu\n",
            shared_derived,clientek_sent,clientek_ack,clientek_encrypted_ack,clientek_responses);
    }
};

bool verify_modern_observation(const PublicPoint& point,const PublicPoint& pin,
    std::span<const std::uint8_t> der,
    std::string_view license_text,std::string_view proof_text,std::string_view beta_text,
    std::uint32_t seconds,const Identity& identity,ClientEkObservation* clientek,Observation& observation) noexcept
{
    observation.decode_stage="pin_mismatch";
    if(point!=pin)return false;
    observation.decode_stage="modern_fields";
    std::array<std::uint8_t,max_license_size> license{};
    std::array<std::uint8_t,72> proof{};
    std::array<std::uint8_t,54> beta{};
    const auto license_size=handshake_detail::decode(license_text,license);
    const auto proof_size=handshake_detail::decode(proof_text,proof);
    if(!license_size||!*license_size||!proof_size||!*proof_size||
        handshake_detail::decode(beta_text,beta)!=beta.size())return false;
    const auto license_bytes=std::span{license}.first(*license_size);
    const auto proof_bytes=std::span{proof}.first(*proof_size);
    observation.decode_stage="license_proof";
    if(!verify_license_proof(der,license_bytes,proof_bytes))return false;
    observation.proof_verified=true;
    observation.decode_stage="license_structure";
    UnverifiedLicenseChain chain{};
    if(!parse_license(license_bytes,chain)||chain.count==0)return false;
    observation.license_blocks=chain.count;
    observation.decode_stage="license_time";
    for(std::size_t i=0;i<chain.count;++i){
        const auto& block=chain.blocks[i];
        if(seconds<block.not_before||seconds>block.not_after)return false;
    }
    if(clientek){
        observation.decode_stage="modern_derivation";
        TemporaryKey temporary;
        LicenseKey peer{};
        if(!temporary.generate()||!derive_license_key(chain,peer)||!temporary.shared_secret(peer,clientek->shared))
            return false;
        clientek->beta=beta;
        observation.shared_derived=true;
        observation.decode_stage="clientek_proof";
        if(!make_clientek_proof(temporary,identity,beta,clientek->proof))return false;
    }
    return true;
}

std::optional<ObservedKey> decode_key(std::span<const std::uint8_t> command,bool compressed,
    std::uint32_t seconds,const std::optional<PublicPoint>& pin,const Identity& identity,
    ClientEkObservation* clientek,Observation& observation) noexcept
{
    observation.compressed=compressed;
    observation.command_size=command.size();
    std::array<std::uint8_t,handshake_detail::initial_text_limit> expanded{};
    if(compressed){
        observation.decode_stage="quicklz";
        const auto decoded=QuickLzDecoder::decode(command,expanded);
        observation.quicklz_status=static_cast<int>(decoded.status);
        if(decoded.status!=QuickLzDecoder::Status::ok||!decoded.size)return std::nullopt;
        command=std::span{expanded}.first(decoded.size);
    }
    if(command.empty())return std::nullopt;
    observation.terminal_null=command.back()==0;
    if(observation.terminal_null)command=command.first(command.size()-1);
    std::string_view text(reinterpret_cast<const char*>(command.data()),command.size());
    const auto first_space=text.find(' ');
    const auto name=text.substr(0,first_space);
    observation.decode_stage=name=="error"?"server_error":"command_name";
    if(first_space==std::string_view::npos||(name!="initivexpand"&&name!="initivexpand2"))
        return std::nullopt;
    text.remove_prefix(first_space+1);
    observation.decode_stage="command_shape";
    if(text.find('|')!=std::string_view::npos||text.find('\0')!=std::string_view::npos)
        return std::nullopt;
    // ReSpeak section 3.2: observe omega by default, or verify the modern
    // response against the caller's pin. Neither path activates a session.
    struct Field { std::string_view name; std::optional<std::string_view> value{}; };
    std::array<Field,4> fields{{{"omega="},{"l="},{"proof="},{"beta="}}};
    while(!text.empty()){
        const auto next=text.find(' ');
        const auto token=text.substr(0,next);
        for(auto& field:std::span{fields}.first(pin?fields.size():1)){
            if(!token.starts_with(field.name))continue;
            if(field.value)return std::nullopt;
            field.value=token.substr(field.name.size());
            break;
        }
        if(next==std::string_view::npos)break;
        text.remove_prefix(next+1);
    }
    observation.decode_stage="omega_absent";
    const auto& omega=fields[0].value;
    if(!omega)return std::nullopt;
    PublicKeyDer der{};
    observation.omega_size=omega->size();
    observation.decode_stage="omega_base64";
    const auto size=handshake_detail::decode(*omega,der);
    if(!size||!*size)return std::nullopt;
    observation.decode_stage="public_der";
    observation.der_size=*size;
    if(*size>=6&&der[0]==0x30&&der[2]==3&&der[3]==2)observation.der_unused_bits=der[4];
    ObservedKey key{{},name=="initivexpand"?ClientHandshakeMode::legacy:ClientHandshakeMode::modern};
    const auto public_der=std::span{der}.first(*size);
    if(!Identity::parse_public_der(public_der,key.point))return std::nullopt;
    if(pin){
        observation.decode_stage="modern_fields";
        if(key.mode!=ClientHandshakeMode::modern||!fields[1].value||!fields[2].value||!fields[3].value||
            !verify_modern_observation(key.point,*pin,public_der,*fields[1].value,*fields[2].value,
                *fields[3].value,seconds,identity,clientek,observation))return std::nullopt;
    }
    return key;
}

std::uint64_t clock_milliseconds(Clock::time_point now) noexcept
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count());
}

WireSend send_probe_wire(void* context,std::span<const std::uint8_t> wire) noexcept
{
    const int fd=*static_cast<int*>(context);
    const auto sent=send(fd,wire.data(),wire.size(),MSG_DONTWAIT|MSG_NOSIGNAL);
    if(sent==static_cast<ssize_t>(wire.size()))return WireSend::accepted;
    if(sent<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return WireSend::would_block;
    return WireSend::fatal;
}

// Diagnostic only. A matching public bootstrap ACK is a wire observation,
// never authenticated proof of session keys or permission to send clientinit.
bool exchange_clientek(UdpCommandDriver<1,1>& driver,std::uint64_t attempt,std::uint16_t initial_packets,
    const ClientEkObservation& transcript,Clock::time_point deadline,Observation& observation) noexcept
{
    observation.stage="clientek_send";
    int fd=driver.fd();
    std::array<char,320> command{};
    const auto length=build_clientek_command(transcript.proof,command);
    if(!length||!initial_packets||initial_packets>CommandAssembly::window_size)return false;
    const auto now=Clock::now();
    const auto stop=std::min(deadline,now+3s);
    ClientEkExchange exchange;
    if(!exchange.stage(attempt,clock_milliseconds(now),clock_milliseconds(stop),{command.data(),*length}))
        return false;
    std::array<std::uint8_t,receive_buffer_limit> raw{};
    for(std::uint16_t id=0;id<initial_packets;++id){
        if(Clock::now()>=stop)return false;
        const auto ack=encode_ack(id);
        const auto size=seal_bootstrap_packet(Direction::client_to_server,{id,0,Type::ack,0},ack,raw);
        if(!size||send_probe_wire(&fd,std::span{raw}.first(*size))!=WireSend::accepted)return false;
    }
    if(exchange.poll(attempt,clock_milliseconds(Clock::now()),send_probe_wire,&fd)!=ReliablePoll::sent)return false;
    observation.clientek_sent=true;
    observation.stage="clientek_ack";
    while(Clock::now()<stop){
        const auto remaining=std::chrono::ceil<std::chrono::milliseconds>(stop-Clock::now()).count();
        if(remaining<=0)break;
        pollfd ready{fd,POLLIN,0};
        const int result=poll(&ready,1,static_cast<int>(remaining));
        if(result<0&&errno==EINTR)continue;
        if(result<=0||(ready.revents&(POLLERR|POLLNVAL|POLLHUP)))break;
        if(!(ready.revents&POLLIN))continue;
        const auto packet=driver.receive_owned_bootstrap(attempt,clock_milliseconds(Clock::now()),raw);
        if(packet.state==UdpSocket::State::failed||packet.state==UdpSocket::State::invalid)break;
        if(packet.state!=UdpSocket::State::ok)continue;
        ++observation.clientek_responses;
        const auto wire=std::span{raw}.first(packet.size);
        if(const auto header=parse_datagram(Direction::server_to_client,wire);
            header&&observation.clientek_responses<=4){
            int ack_target=-1;
            if(header->header.type==Type::ack&&header->payload.size()==2){
                std::array<std::uint8_t,2> plaintext{};
                if(open_bootstrap_packet(Direction::server_to_client,wire,plaintext))
                    ack_target=read_be16(plaintext.data());
            }
            std::fprintf(stderr,"observer_clientek_reply=%zu type=%d id=%u flags=%u bytes=%zu public_ack_target=%d\n",
                observation.clientek_responses,static_cast<int>(header->header.type),
                static_cast<unsigned>(header->header.packet_id),static_cast<unsigned>(header->header.flags),
                packet.size,ack_target);
        }
        if(driver.matches_observed_clientek_ack(attempt,transcript.beta,transcript.shared,wire)){
            observation.clientek_encrypted_ack=true;
            return true;
        }
        if(match_early_bootstrap_ack(wire,1))observation.clientek_ack=true;
    }
    return observation.clientek_ack;
}

std::optional<ObservedKey> observe_key(const sockaddr_in& endpoint,std::uint32_t seconds,
    const std::optional<PublicPoint>& pin,bool try_clientek,Observation& observation)
{
    using Phase=UdpOwnedPhase;
    using Step=OwnedHandshakeStep;
    using Socket=UdpSocket::State;
    Identity temporary;
    if(!temporary.generate()) return std::nullopt;
    std::array<char,1> response{};
    UdpCommandDriver<1,1> driver(response);
    if(driver.open(reinterpret_cast<const sockaddr*>(&endpoint),sizeof(endpoint))!=0) return std::nullopt;
    const auto attempt=driver.attempt();
    const auto start=Clock::now();
    const auto deadline=start+(try_clientek?15s:10s);
    // Both variants share Init1. Only the explicit clientek probe sends
    // bootstrap ACKs. Neither path activates a session or sends clientinit.
    if(!driver.begin_owned_init(attempt,try_clientek?ClientHandshakeMode::modern:ClientHandshakeMode::legacy,
        seconds,start,deadline)) return std::nullopt;
    observation.stage="init1";

    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    // Bootstrap EAX uses public material. This queue is isolated from all
    // session state, and its output is only an untrusted key observation.
    CommandAssembly negotiation(Type::command);
    std::array<std::uint8_t,handshake_detail::initial_text_limit> command{};
    for(;;){
        const auto now=Clock::now();
        if(now>=deadline) return std::nullopt;
        const auto plan=driver.owned_bootstrap_plan(attempt,now);
        if(!plan||plan->phase==Phase::expired) return std::nullopt;
        if(plan->phase==Phase::solve||plan->phase==Phase::identity_reply||plan->phase==Phase::finish_init){
            observation.stage=plan->phase==Phase::solve?"solve":
                plan->phase==Phase::identity_reply?"identity_reply":"finish_init";
            if(service_owned_handshake_work(driver,attempt,now,temporary,PublicPoint{},seconds,{},1024)!=Step::progress)
                return std::nullopt;
            continue;
        }
        if(plan->phase!=Phase::init1&&plan->phase!=Phase::negotiation) return std::nullopt;
        observation.stage=plan->phase==Phase::init1?"init1":"negotiation";

        short events=0;
        if(plan->read_interest) events|=POLLIN;
        if(plan->write_interest) events|=POLLOUT;
        const auto remaining=std::chrono::ceil<std::chrono::milliseconds>(std::min(plan->deadline,deadline)-now);
        pollfd ready{driver.fd(),events,0};
        const int result=poll(&ready,1,static_cast<int>(std::max(remaining,0ms).count()));
        if(result<0&&errno==EINTR) continue;
        if(result<0||(ready.revents&(POLLERR|POLLNVAL|POLLHUP))) return std::nullopt;
        if(result==0) continue;
        const auto received_at=Clock::now();
        if(plan->phase==Phase::init1&&(ready.revents&POLLIN)&&plan->read_interest){
            const auto packet=driver.receive_init_one(attempt,received_at,raw);
            if(packet.transport==Socket::ok)++observation.init_received;
            if(packet.server_error)observation.init_error=packet.server_error;
            if(driver.attempt()!=attempt) return std::nullopt;
            continue;
        }
        if(plan->phase==Phase::negotiation&&(ready.revents&POLLIN)){
            const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(received_at.time_since_epoch()).count();
            if(ms<0) return std::nullopt;
            const auto packet=driver.receive_owned_bootstrap(attempt,static_cast<std::uint64_t>(ms),raw);
            if(packet.state==Socket::failed||packet.state==Socket::invalid) return std::nullopt;
            if(packet.state==Socket::ok){
                ++observation.negotiation_received;
                observation.last_size=packet.size;
                const auto wire=std::span{raw}.first(packet.size);
                if(const auto header=parse_datagram(Direction::server_to_client,wire)){
                    observation.last_type=static_cast<int>(header->header.type);
                    observation.last_flags=header->header.flags;
                }
                if(wire.size()>normal_outgoing_limit)continue;
                const auto opened=open_bootstrap_packet(Direction::server_to_client,wire,scratch);
                if(!opened||opened->header.type!=Type::command||!opened->size)continue;
                const auto input=negotiation.insert(opened->header,0,std::span{scratch}.first(opened->size));
                if(input.state!=CommandAssembly::Input::accepted)continue;
                ++observation.accepted;
                const auto message=negotiation.take(command);
                if(message.state==CommandAssembly::Output::wait)continue;
                if(message.state!=CommandAssembly::Output::ready)return std::nullopt;
                ++observation.assembled;
                ClientEkObservation proof{};
                auto key=decode_key(std::span{command}.first(message.size),message.compressed,seconds,pin,
                    temporary,try_clientek?&proof:nullptr,observation);
                if(key&&try_clientek&&!exchange_clientek(driver,attempt,negotiation.window().base(),
                    proof,deadline,observation))return std::nullopt;
                return key;
            }
            continue;
        }
        const auto action=service_owned_handshake_io(driver,attempt,received_at,
            (ready.revents&POLLIN)!=0,(ready.revents&POLLOUT)!=0,raw,scratch);
        if(action==Step::failed||action==Step::invalid||action==Step::stale) return std::nullopt;
        if(plan->phase==Phase::init1&&action==Step::progress)++observation.init_sent;
    }
}
} // namespace

int main(int argc,char** argv)
{
    const bool try_clientek=argc==5&&std::string_view(argv[4])=="--clientek";
    if(argc<2||(argc>4&&!try_clientek)){
        std::fputs("Usage: mssv_native_local_server_key [IPv4] <UDP-port> [base64-server-pin [--clientek]]\n",stderr);
        return 2;
    }
    const std::string_view port=argv[argc==2?1:2];
    unsigned value=0;
    const auto parsed=std::from_chars(port.data(),port.data()+port.size(),value);
    if(parsed.ec!=std::errc{}||parsed.ptr!=port.data()+port.size()||value==0||value>65535) return 2;
    sockaddr_in endpoint{};
    endpoint.sin_family=AF_INET;
    endpoint.sin_port=htons(static_cast<std::uint16_t>(value));
    endpoint.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(argc>=3&&inet_pton(AF_INET,argv[1],&endpoint.sin_addr)!=1) return 2;
    std::optional<PublicPoint> pin;
    if(argc>=4){
        pin.emplace();
        if(handshake_detail::decode(argv[3],*pin)!=pin->size()||pin->front()!=4)return 2;
    }
    const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if(seconds<0||static_cast<std::uint64_t>(seconds)>std::numeric_limits<std::uint32_t>::max()) return 2;
    Observation observation{};
    if(try_clientek&&!modern_key_available()){std::fputs("modern_backend_unavailable\n",stderr);return 2;}
    const auto key=observe_key(endpoint,static_cast<std::uint32_t>(seconds),pin,try_clientek,observation);
    if(!key){observation.report();std::fputs("local_protocol_key_unavailable\n",stderr);return 1;}
    std::fprintf(stderr,"observed_local_protocol=%s\n",key->mode==ClientHandshakeMode::modern?"modern":"legacy");
    if(pin)std::fprintf(stderr,"observer_proof_verified=1 license_blocks=%zu\n",observation.license_blocks);
    if(try_clientek)std::fprintf(stderr,
        "observer_shared_derived=1 clientek_sent=1 clientek_bootstrap_ack=%d clientek_encrypted_ack=%d clientek_responses=%zu\n",
        observation.clientek_ack,observation.clientek_encrypted_ack,observation.clientek_responses);
    constexpr std::string_view hex="0123456789abcdef";
    std::array<char,PublicPoint{}.size()*2+1> output{};
    for(std::size_t i=0;i<key->point.size();++i){
        const auto byte=key->point[i];
        output[i*2]=hex[byte>>4];
        output[i*2+1]=hex[byte&15];
    }
    output.back()='\n';
    return std::fwrite(output.data(),1,output.size(),stdout)==output.size()&&std::fflush(stdout)==0?0:1;
}
