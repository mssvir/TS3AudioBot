// Licensed under the Open Software License v. 3.0.
// Bounded login-only diagnostic through the production Native transport.
#include "mssv/ts_owned_connection.h"
#include "mssv/ts_client_commands.h"
#include "mssv/ts_channel_membership.h"
#include "test_identity_store.h"
#ifdef MSSV_NATIVE_VOICE_RECEIVER
#include "test_voice_receiver.h"
#endif
#include <arpa/inet.h>
#include <poll.h>
#include <cerrno>
#include <cstdio>
#include <limits>

namespace {
using namespace mssv::ts;
using namespace std::chrono_literals;
using Clock=InitState::Clock;

template<std::size_t N> struct PrivateLine {
    std::array<char,N> bytes{};
    ~PrivateLine(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    std::optional<std::string_view> read(bool empty=false) noexcept
    {
        std::size_t n=0;
        for(;;){
            const int c=std::getchar();
            if(c=='\n')return n||empty?std::optional<std::string_view>{{bytes.data(),n}}:std::nullopt;
            if(c==EOF||c==0||c=='\r'||n==N)return std::nullopt;
            bytes[n++]=static_cast<char>(c);
        }
    }
};
bool decode_pin(std::string_view input,PublicPoint& pin) noexcept
{
    if(input.size()!=pin.size()*2)return false;
    const auto nibble=[](char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:
        c>='A'&&c<='F'?c-'A'+10:-1;};
    for(std::size_t i=0;i<pin.size();++i){
        const int hi=nibble(input[2*i]),lo=nibble(input[2*i+1]);
        if(hi<0||lo<0)return false;
        pin[i]=static_cast<std::uint8_t>(hi*16+lo);
    }
    return pin[0]==4;
}
bool hash_shape(std::string_view h) noexcept
{
    if(h.empty())return true;
    std::array<std::uint8_t,20> decoded{};
    return h.size()==28&&handshake_detail::decode(h,decoded)==decoded.size();
}
int run(const sockaddr_in& endpoint,const Identity& identity,const PublicPoint& pin,
        std::string_view clientinit,std::uint32_t seconds,std::uint64_t expected_channel=0
#ifdef MSSV_NATIVE_VOICE_RECEIVER
        ,TestVoiceReceiver* receiver=nullptr
#endif
        )
{
    std::array<char,command_text_limit> response{};
    OwnedConnection<> owner(identity,pin,response,true);
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
    std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
    std::array<std::uint8_t,command_text_limit> text{};
    const auto start=Clock::now();
#ifdef MSSV_NATIVE_VOICE_RECEIVER
    const auto deadline=start+(receiver?60s:30s);
#else
    const auto deadline=start+30s;
#endif
    const auto id=owner.start(reinterpret_cast<const sockaddr*>(&endpoint),sizeof(endpoint),
        ClientHandshakeMode::modern,seconds,start,deadline,clientinit);
    if(!id){std::puts("probe_start_failed");return 1;}
#ifdef MSSV_NATIVE_VOICE_RECEIVER
    if(receiver&&(!expected_channel||!receiver->begin(*id))){(void)owner.stop(*id);return 1;}
    bool receiver_subscription_pending=false,receiver_subscribed=false;
#endif
    bool activated=false,init_sent=false,confirmed=false,channel_pending=false,channel_verified=false;
    constexpr std::uint64_t membership_token=1;
    std::uint16_t client_id=0;
    std::size_t clientinfo_notifications=0;
    ClientUid self_uid{};
    ChannelPlaybackGuard membership;
    if(expected_channel&&!identity.uid(self_uid)){(void)owner.stop(*id);return 1;}
    std::array<char,normal_outgoing_limit> query{};
    std::optional<UdpOwnedPhase> last_phase;
    const auto result=[&](){
        using S=OwnedHandshakeStep;
        using O=SessionGateOutput;
        while(Clock::now()<deadline){
            const auto now=Clock::now();
            const auto plan=owner.plan(*id,now);
            if(!plan){std::puts("probe_plan_failed");return 1;}
            if(plan->bootstrap_phase)last_phase=plan->bootstrap_phase;
            if(plan->needs_work){
                const auto step=owner.service_work(*id,now,seconds,1024);
                if(step==S::failed||step==S::stale||step==S::invalid){
                    std::puts("probe_handshake_failed");return 1;
                }
                if(step==S::activated){activated=true;std::puts("probe_clientek_key_confirmed");}
                continue;
            }
            if(plan->normal_command||plan->low_command){
                const auto msg=owner.take(*id,now,plan->normal_command?Type::command:Type::command_low,assembled,text);
                if(msg.status==O::invalid||msg.status==O::failed){
                    std::puts("probe_command_failed");
                    std::printf("probe_session_command_issue=%u\n",static_cast<unsigned>(msg.issue));
                    if(msg.issue==SessionCommandIssue::lexical){
                        std::printf("probe_lexical_issue=%u notification=%u size=%zu\n",
                            static_cast<unsigned>(msg.lexical.issue),
                            static_cast<unsigned>(msg.lexical.notification),msg.lexical.size);
                        if(msg.lexical.unknown_head!=UnknownCommandHead::none)
                            std::printf("probe_lexical_head=%u\n",static_cast<unsigned>(msg.lexical.unknown_head));
                    }
                    return 1;
                }
                if(msg.size){
                    const std::string_view wire{reinterpret_cast<const char*>(text.data()),msg.size};
                    if((channel_pending||channel_verified)&&!membership.observe(*id,wire)){
                        std::puts("probe_channel_snapshot_failed");return 1;
                    }
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                    if(receiver&&(receiver_subscription_pending||receiver_subscribed)&&
                        !receiver->observe(wire,receiver_subscribed)){
                        std::puts("receiver_sender_membership_failed");return 1;
                    }
#endif
                    if(channel_pending&&wire.substr(0,wire.find(' '))=="notifyclientinfo"){
                        ++clientinfo_notifications;
                        // No raw notification values or identifiers leave the probe.
                        std::printf("probe_clientinfo_shape=%u\n",
                            inspect_clientinfo_notification_shape(wire,client_id,
                                expected_channel,{self_uid.data(),self_uid.size()}));
                    }
                    const auto error=parse_command_error({reinterpret_cast<const char*>(text.data()),msg.size});
                    if(error&&!error->ok()){
                        std::printf("probe_server_error=%u\n",static_cast<unsigned>(error->id));return 1;
                    }
                }
                if(msg.status==O::confirmed&&owner.ready()){
                    const auto server=parse_initserver({reinterpret_cast<const char*>(text.data()),msg.size});
                    if(!server)return 1;
                    client_id=server->client_id;
                    confirmed=true;std::puts("probe_initserver_authenticated");
                }
                if(channel_pending&&msg.response&&msg.response->kind==ResponseInput::completed){
                    if(!membership.confirm_snapshot(*id,*msg.response)){
                        const auto snapshot_issue=inspect_self_channel_snapshot(*msg.response,membership_token,
                            expected_channel,{self_uid.data(),self_uid.size()},client_id);
                        std::printf("probe_snapshot_issue=%u\n",static_cast<unsigned>(snapshot_issue));
                        // Redacted diagnostics only: never print the response, UID or channel fields.
                        const auto& snapshot=*msg.response;
                        ParsedCommandText parsed{};
                        const bool syntax=parse_command_text(snapshot.body,CommandTextKind::response,
                            parsed,nullptr,CommandTextDialect::server_empty_fields);
                        bool cid_present=false,uid_present=false;
                        if(syntax){
                            for(std::size_t i=0;i<parsed.field_count;++i){
                                cid_present|=parsed.fields[i].key=="cid";
                                uid_present|=parsed.fields[i].key=="client_unique_identifier";
                            }
                        }
                        std::printf("probe_clientinfo_notifications=%zu\n",clientinfo_notifications);
                        std::printf("probe_snapshot_body_size=%zu\n",snapshot.body.size());
                        std::printf("probe_snapshot_token_match=%u\n",static_cast<unsigned>(
                            snapshot.request&&snapshot.request->token==membership_token));
                        std::printf("probe_snapshot_error_ok=%u\n",static_cast<unsigned>(
                            snapshot.error&&snapshot.error->ok()));
                        std::printf("probe_snapshot_parse_ok=%u\n",static_cast<unsigned>(syntax));
                        std::printf("probe_snapshot_rows=%zu\n",static_cast<std::size_t>(parsed.row_count));
                        std::printf("probe_snapshot_cid_present=%u\n",static_cast<unsigned>(cid_present));
                        std::printf("probe_snapshot_uid_present=%u\n",static_cast<unsigned>(uid_present));
                        std::puts("probe_channel_snapshot_failed");return 1;
                    }
                    channel_pending=false;channel_verified=true;
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                    // The runner starts the sender on this marker. For a receiver,
                    // defer it until its own scoped subscription is also confirmed.
                    if(!receiver){
#endif
                        std::puts("probe_channel_snapshot_verified");
                        std::fflush(stdout);
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                    }
#endif
                }
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                if(receiver&&receiver_subscription_pending&&msg.response&&
                    msg.response->kind==ResponseInput::completed){
                    if(!membership.permits(*id)||!verify_receiver_subscription(*msg.response)){
                        std::puts("receiver_subscription_failed");return 1;
                    }
                    receiver_subscription_pending=false;receiver_subscribed=true;
                    std::puts("receiver_subscription_verified");
                    std::puts("probe_channel_snapshot_verified");
                    std::fflush(stdout);
                }
#endif
                continue;
            }
            if(confirmed&&!plan->write_interest){
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                if(receiver&&channel_verified){
                    if(!receiver_subscribed&&!receiver_subscription_pending){
                        std::array<char,20> decimal{};
                        const auto n=std::to_chars(decimal.data(),decimal.data()+decimal.size(),expected_channel);
                        if(n.ec!=std::errc{})return 1;
                        const std::array<CommandField,1> fields{{{"cid",{decimal.data(),
                            static_cast<std::size_t>(n.ptr-decimal.data())}}}};
                        const auto staged=owner.request(*id,now,"channelsubscribe",fields,
                            receiver_subscription_token,5000,query);
                        if(staged.status==TrackedSendStatus::staged){
                            receiver_subscription_pending=true;continue;
                        }
                        if(staged.status!=TrackedSendStatus::busy){
                            std::puts("receiver_subscription_failed");return 1;
                        }
                    }
                    if(receiver_subscribed){
                        if(receiver->failed()){std::puts("receiver_voice_failed");return 1;}
                        if(receiver->complete()){
                            if(std::fflush(stderr)!=0)return 1;
                            std::puts("receiver_decode_complete");return 0;
                        }
                    }
                }else
#endif
                if(!expected_channel||channel_verified){std::puts("probe_login_only_complete");return 0;}
                if(!channel_pending&&!channel_verified){
                    std::array<char,5> decimal{};
                    const auto n=std::to_chars(decimal.data(),decimal.data()+decimal.size(),client_id);
                    if(n.ec!=std::errc{})return 1;
                    const std::array<CommandField,1> fields{{{"clid",{decimal.data(),
                        static_cast<std::size_t>(n.ptr-decimal.data())}}}};
                    const auto staged=owner.request(*id,now,"clientinfo",fields,membership_token,5000,query);
                    if(staged.status==TrackedSendStatus::staged){
                        if(!membership.begin(*id,client_id,expected_channel,membership_token,
                            {self_uid.data(),self_uid.size()})){
                            std::puts("probe_channel_query_failed");return 1;
                        }
                        clientinfo_notifications=0;
                        channel_pending=true;continue;
                    }
                    if(staged.status!=TrackedSendStatus::busy){
                        std::puts("probe_channel_query_failed");return 1;
                    }
                }
            }
            const auto until=std::min(plan->deadline.value_or(deadline),deadline);
            const auto delay=std::chrono::ceil<std::chrono::milliseconds>(until-now).count();
            pollfd ready{plan->fd,static_cast<short>((plan->read_interest?POLLIN:0)|
                (plan->write_interest?POLLOUT:0)),0};
            const int polled=poll(&ready,1,static_cast<int>(std::clamp<std::int64_t>(delay,0,1000)));
            if(polled<0&&errno==EINTR)continue;
            if(polled<0||(ready.revents&(POLLERR|POLLNVAL|POLLHUP))){std::puts("probe_poll_failed");return 1;}
            const auto io=owner.service_io(*id,Clock::now(),(ready.revents&POLLIN)!=0,
                (ready.revents&POLLOUT)!=0,raw,scratch
#ifdef MSSV_NATIVE_VOICE_RECEIVER
                ,receiver&&receiver_subscribed?receiver->sink():IncomingVoiceSink{}
#endif
                );
            if(io.step==S::failed||io.step==S::invalid||io.step==S::stale){
                std::puts("probe_transport_failed");return 1;
            }
            if(activated&&!init_sent&&io.datagram_sent){
                init_sent=true;std::puts("probe_clientinit_sent");
            }
        }
        std::puts("probe_deadline");return 1;
    }();
    membership.close(*id);
    if(result){
        const auto d=owner.bootstrap_diagnostic();
        std::printf("probe_bootstrap_phase=%d issue=%u fragments=%u\n",
            last_phase?static_cast<int>(*last_phase):-1,static_cast<unsigned>(d.issue),
            static_cast<unsigned>(d.accepted));
    }
    (void)owner.stop(*id);
    OPENSSL_cleanse(self_uid.data(),self_uid.size());
    OPENSSL_cleanse(query.data(),query.size());
    OPENSSL_cleanse(response.data(),response.size());
    OPENSSL_cleanse(assembled.data(),assembled.size());
    OPENSSL_cleanse(text.data(),text.size());
    OPENSSL_cleanse(scratch.data(),scratch.size());
#ifdef MSSV_NATIVE_VOICE_RECEIVER
    if(receiver){
        receiver->report();
        // A protocol failure can already have closed the UDP driver. Its
        // transport attempt is zero exactly when no socket remains open.
        if(!receiver->close()||owner.attempt()!=0){
            std::puts("receiver_cleanup_failed");return 1;
        }
        std::puts("receiver_socket_decoder_cleanup_verified");
    }
#endif
    return result;
}
}

int main(int argc,char** argv)
{
    if(argc==2&&std::string_view(argv[1])=="--help"){
#ifdef MSSV_NATIVE_VOICE_RECEIVER
        std::puts("Usage: mssv_native_voice_receiver <numeric IPv4> <port> --generate-identity "
            "--verify-channel-id <approved numeric ID> --receive-from-test-bot "
            "<absolute-private-directory> <sender-bot-id> <expected-20ms-packets>\n"
            "For a reconnect test, replace --generate-identity with --reuse-identity "
            "<absolute-private-directory> <independent-receiver-bot-id>.\n"
            "Private stdin: pin and seven clientinit lines as in the login probe. "
            "Wait for probe_channel_snapshot_verified before starting the sender. "
            "PCM is binary stereo 48 kHz S16LE on stderr: capture privately. "
            "Only stdout contains redacted diagnostic receipts.");return 0;
#else
        std::puts("Usage: mssv_native_session_probe <numeric IPv4> <port>\n"
            "Private stdin, nine LF-terminated lines: official identity, pinned hex point, "
            "nickname, version, platform, version signature, authorized channel, channel password hash, server password hash.\n"
            "Login only; never sends voice.\n"
            "Optional --verify-channel-id <approved numeric ID>: verify a read-only self channel snapshot.\n"
            "Precede it with --generate-identity to create a fresh identity in memory and omit the first stdin line.\n"
            "Use --reuse-identity <absolute-private-directory> <bot-id> before --verify-channel-id\n"
            "to create or reload that bot's persistent identity with the same stdin format.\n"
            "Use --prepare-test-identity <absolute-private-directory> <bot-id> without an endpoint to provision it offline.\n"
            "Optional --guest-login-only: read only the hex pin on stdin; generate an ephemeral identity; "
            "request the server-selected default channel without passwords. No retries.");return 0;
#endif
    }
#ifdef MSSV_NATIVE_VOICE_RECEIVER
    const bool receiver_generate=argc==10&&std::string_view(argv[3])=="--generate-identity";
    const bool receiver_reuse=argc==12&&std::string_view(argv[3])=="--reuse-identity";
    if(!receiver_generate&&!receiver_reuse)return 2;
    const int sender_arg=receiver_reuse?8:6;
    if(std::string_view(argv[sender_arg-2])!="--verify-channel-id"||
        std::string_view(argv[sender_arg])!="--receive-from-test-bot")return 2;
    const std::string_view packets=argv[sender_arg+3];
    unsigned expected_packets=0;
    const auto packet_number=std::from_chars(packets.data(),packets.data()+packets.size(),expected_packets);
    if(packet_number.ec!=std::errc{}||packet_number.ptr!=packets.data()+packets.size()||
        !expected_packets||expected_packets>TestVoiceReceiver::max_packets)return 2;
    // Reuse the login argument parser. The sender store must already exist.
    // A reconnect test can reuse a distinct, run-scoped receiver identity.
    argc=sender_arg;
#endif
    if(argc==4&&std::string_view(argv[1])=="--prepare-test-identity"){
        Identity identity;
        IdentityOffsets offsets{};
        const auto status=open_test_identity(argv[2],argv[3],identity,offsets);
        if(status==TestIdentityStatus::unavailable){
            std::puts("probe_identity_store_unavailable");return 2;
        }
        std::puts(status==TestIdentityStatus::created?"probe_identity_created":"probe_identity_reused");
        return 0;
    }
    const bool guest=argc==4&&std::string_view(argv[3])=="--guest-login-only";
    const bool generate_identity=argc==6&&std::string_view(argv[3])=="--generate-identity";
    const bool reuse_identity=argc==8&&std::string_view(argv[3])=="--reuse-identity";
    const int guard_arg=reuse_identity?6:(generate_identity?4:3);
    const bool verify_channel=argc==guard_arg+2&&std::string_view(argv[guard_arg])=="--verify-channel-id";
    if(argc!=3&&!guest&&!verify_channel)return 2;
    std::uint64_t expected_channel=0;
    if(verify_channel){
        const std::string_view value=argv[guard_arg+1];
        const auto number=std::from_chars(value.data(),value.data()+value.size(),expected_channel);
        if(number.ec!=std::errc{}||number.ptr!=value.data()+value.size()||!expected_channel)return 2;
    }
    const std::string_view port=argv[2];
    unsigned number=0;
    const auto parsed=std::from_chars(port.data(),port.data()+port.size(),number);
    sockaddr_in endpoint{};endpoint.sin_family=AF_INET;
    if(parsed.ec!=std::errc{}||parsed.ptr!=port.data()+port.size()||!number||number>65535||
        inet_pton(AF_INET,argv[1],&endpoint.sin_addr)!=1||!modern_key_available())return 2;
    endpoint.sin_port=htons(static_cast<std::uint16_t>(number));
    if(guest){
        // Public, coherent version tuple from the managed repository's
        // TSLib/Generated/TsVersion.gen.cs (VER_LIN_3_5_3).
        // No privileged credentials or channel selection. One guest attempt.
        PrivateLine<130> pin_line;
        const auto pin_text=pin_line.read();
        Identity identity;IdentityOffsets offsets{};PublicPoint pin{};ClientUid uid{};
        if(!pin_text||!decode_pin(*pin_text,pin)||!identity.generate_with_default_security(offsets)||
            !identity.uid(uid)){
            std::puts("probe_guest_identity_failed");return 2;
        }
        ClientInitFields fields{};
        fields.nickname="MSSV-Native-Login-Probe";
        fields.version="3.5.3 [Build: 1587971024]";
        fields.platform="Linux";
        fields.version_sign="59chu1YQ1W4DdVj+yJOVmwhJK7s9p9FatqIjQRxEDmIb0CcDDO/K8CrbVnBHbD67/cExJbC3PjC/o/n0pDbiCg==";
        fields.key_offset=offsets.valid;fields.hwid={uid.data(),uid.size()};
        PrivateLine<normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> init;
        const auto size=build_clientinit_command(fields,init.bytes);
        OPENSSL_cleanse(uid.data(),uid.size());
        if(!size){std::puts("probe_clientinit_invalid");return 2;}
        const auto unix_seconds=std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if(unix_seconds<0||static_cast<std::uint64_t>(unix_seconds)>std::numeric_limits<std::uint32_t>::max())return 2;
        return run(endpoint,identity,pin,{init.bytes.data(),*size},static_cast<std::uint32_t>(unix_seconds));
    }
    PrivateLine<512> identity_line;
    PrivateLine<130> pin_line;
    PrivateLine<128> nickname,version,platform;
    PrivateLine<256> sign,channel;
    PrivateLine<64> channel_hash,server_hash;
    const auto ident=(generate_identity||reuse_identity)?std::nullopt:identity_line.read();
    const auto pin_text=pin_line.read(),n=nickname.read(),v=version.read(),
        p=platform.read(),s=sign.read(),c=channel.read(),ch=channel_hash.read(true),sh=server_hash.read(true);
    Identity identity;IdentityOffsets offsets{};PublicPoint pin{};ClientUid uid{};
    if(!pin_text||!n||!v||!p||!s||!c||!ch||!sh||!decode_pin(*pin_text,pin)||
        !hash_shape(*ch)||!hash_shape(*sh)){
        std::puts("probe_invalid_private_input");return 2;
    }
    if(reuse_identity){
        if(open_test_identity(argv[4],argv[5],identity,offsets)==TestIdentityStatus::unavailable){
            std::puts("probe_identity_store_unavailable");return 2;
        }
    }else if(generate_identity){
        if(!identity.generate_with_default_security(offsets)){
            std::puts("probe_identity_generation_failed");return 2;
        }
    }else if(!ident||ident->find('V')==std::string_view::npos||!identity.import_identity_string(*ident,offsets)){
        std::puts("probe_invalid_private_input");return 2;
    }
    if(!identity.uid(uid)){
        std::puts("probe_identity_uid_failed");return 2;
    }
#ifdef MSSV_NATIVE_VOICE_RECEIVER
    ClientUid sender_uid{};
    {
        Identity sender;IdentityOffsets sender_offsets{};
        if(open_test_identity(argv[sender_arg+1],argv[sender_arg+2],sender,sender_offsets,false)!=TestIdentityStatus::loaded||
            !sender.uid(sender_uid)||sender_uid==uid){
            std::puts("receiver_sender_identity_unavailable");return 2;
        }
    }
    TestVoiceReceiver receiver(sender_uid,expected_channel,expected_packets);
    OPENSSL_cleanse(sender_uid.data(),sender_uid.size());
#endif
    ClientInitFields fields{};
    fields.nickname=*n;fields.version=*v;fields.platform=*p;fields.version_sign=*s;
    fields.default_channel=*c;fields.default_channel_password_hash=*ch;fields.server_password_hash=*sh;
    fields.key_offset=offsets.valid;fields.hwid={uid.data(),uid.size()};
    PrivateLine<normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> init;
    const auto size=build_clientinit_command(fields,init.bytes);
    OPENSSL_cleanse(uid.data(),uid.size());
    OPENSSL_cleanse(identity_line.bytes.data(),identity_line.bytes.size());
    if(!size){std::puts("probe_clientinit_invalid");return 2;}
    const auto unix_seconds=std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if(unix_seconds<0||static_cast<std::uint64_t>(unix_seconds)>std::numeric_limits<std::uint32_t>::max())return 2;
    return run(endpoint,identity,pin,{init.bytes.data(),*size},static_cast<std::uint32_t>(unix_seconds),expected_channel
#ifdef MSSV_NATIVE_VOICE_RECEIVER
        ,&receiver
#endif
        );
}
