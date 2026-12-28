// Licensed under the Open Software License v. 3.0.
// Experimental local service with opt-in playback from trusted startup data.
#include "mssv/native_service_poll.h"
#include "mssv/native_token_snapshot.h"
#include "mssv/native_token_store.h"
#include "mssv/native_utc_ticks.h"
#include "mssv/native_bot_lifecycle.h"
#include "mssv/native_local_playback_commands.h"
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
#include "mssv/native_remote_media.h"
#include "mssv/native_icy_transport.h"
#include "mssv/native_hls_media.h"
#endif
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
#include "mssv/native_youtube_plugin_loader.h"
#endif
#include "mssv/ts_client_commands.h"
#include "endpoint_trust.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>
#include <sys/signalfd.h>
#include <sys/stat.h>

namespace mssv {class NativeYoutubePluginHandle;}
namespace {
using namespace mssv::ts;
// Capacity is admission, not a claim of concurrent live transport proof.
constexpr std::size_t bot_capacity=64;
constexpr std::size_t template_capacity=96;
constexpr std::size_t catalog_capacity=bot_capacity+template_capacity;
// Names and display servers are bounded by 128 and 256 UTF-8 bytes;
// even doubled JSON escapes and object syntax fit this per-response bound.
constexpr std::size_t catalog_body_capacity=catalog_capacity*(2*(128+256)+96)+2;
struct Fd {
    int value=-1;
    ~Fd(){if(value>=0)(void)::close(value);}
};
// Startup inputs are passed as already opened, owner-private regular
// files. Read at offset zero without depending on the launcher's offset.
std::optional<std::size_t> read_startup_file(int fd,std::span<char> buffer) noexcept
{
    struct stat st{};
    const int flags=fcntl(fd,F_GETFL);
    if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||fstat(fd,&st)!=0||
        !S_ISREG(st.st_mode)||st.st_uid!=geteuid()||(st.st_mode&0077)||
        st.st_size<0||static_cast<std::uintmax_t>(st.st_size)>=buffer.size())return {};
    ssize_t length;
    do {length=pread(fd,buffer.data(),buffer.size(),0);} while(length<0&&errno==EINTR);
    if(length!=st.st_size)return {};
    return static_cast<std::size_t>(length);
}
struct Credential {
    std::array<char,386> bytes{};
    std::string_view uid,token;
    NativeTokenSnapshot<> snapshot;
    NativeTokenStore<> store;
    bool snapshot_mode=false,store_mode=false;
    bool read_templates=false;
    std::array<std::optional<BotRegistration>,bot_capacity> read_bots{};
    ~Credential(){OPENSSL_cleanse(bytes.data(),bytes.size());}
    bool load(int fd) noexcept
    {
        const auto length=read_startup_file(fd,bytes);
        if(!length||*length<3)return false;
        std::string_view value(bytes.data(),*length);
        if(value.ends_with('\n'))value.remove_suffix(1);
        const auto colon=value.find(':');
        if(colon==std::string_view::npos)return false;
        uid=value.substr(0,colon);token=value.substr(colon+1);
        return api_auth_detail::valid_credential(uid,128)&&
            api_auth_detail::valid_credential(token,256);
    }
    bool load_read_grant(int grant_fd) noexcept
    {
        // The snapshot establishes identity only. A different, explicit
        // owner-private startup input selects the one read-only principal.
        // Never derive a rights grant from the token rows themselves.
        const auto length=read_startup_file(grant_fd,bytes);
        if(!length)return false;
        uid={bytes.data(),*length};
        if(uid.ends_with('\n'))uid.remove_suffix(1);
        return api_auth_detail::valid_credential(uid,128)&&uid.find(':')==uid.npos;
    }
    bool load_snapshot(int fd,int grant_fd) noexcept
    {
        if(!load_read_grant(grant_fd)||!snapshot.load_fd(fd))return false;
        snapshot_mode=true;return true;
    }
    bool load_store(int fd,int grant_fd) noexcept
    {
        if(!load_read_grant(grant_fd)||!store.open_store(fd))return false;
        store_mode=true;return true;
    }
    static std::optional<std::string_view> lookup(void* context,std::string_view uid) noexcept
    {
        const auto& c=*static_cast<const Credential*>(context);
        if(c.snapshot_mode||c.store_mode){
            const auto now=mssv::utc_now_ticks();
            if(!now)return {};
            return c.store_mode?c.store.active(uid,*now):c.snapshot.active(uid,*now);
        }
        return uid==c.uid?std::optional<std::string_view>{c.token}:std::nullopt;
    }
    static bool right(void* context,const ApiPrincipal& principal,std::string_view command,
        const ApiReadScope& scope) noexcept
    {
        const auto& c=*static_cast<const Credential*>(context);
        if(principal.status!=ApiAuthStatus::authenticated||principal.user()!=c.uid)return false;
        if(scope.kind==ApiReadScope::Kind::active)
            return scope.registration&&std::ranges::find(c.read_bots,scope.registration)!=c.read_bots.end()&&
                (command=="cmd.bot.list"||command=="cmd.bot.info"||
                    (c.read_templates&&command=="cmd.bot.info.template"));
        if(command=="cmd.bot.list"&&scope.kind==ApiReadScope::Kind::global)return true;
        if(command=="cmd.bot.use"&&scope.kind==ApiReadScope::Kind::global)
            return std::ranges::any_of(c.read_bots,[](const auto& bot){return bot.has_value();});
        return c.read_templates&&(command=="cmd.bot.list"||command=="cmd.bot.info.template");
    }
};
struct OfflineTemplates {
    static constexpr std::size_t capacity=template_capacity;
    // One row per template, with an optional tab-separated display server.
    // This startup snapshot contains metadata only. It never supplies a
    // connection address or any credentials.
    std::array<char,capacity*(128+1+256+1)+1> bytes{};
    std::array<OfflineBotTemplateView,capacity> entries{};
    std::size_t count=0;
    bool load(int fd) noexcept
    {
        const auto length=read_startup_file(fd,bytes);
        if(!length)return false;
        std::string_view remaining(bytes.data(),*length);
        while(!remaining.empty()){
            if(count==capacity)return false;
            const auto newline=remaining.find('\n');
            const auto row=remaining.substr(0,newline);
            const auto tab=row.find('\t');
            auto& entry=entries[count++];
            entry.name=row.substr(0,tab);
            if(tab!=std::string_view::npos){
                const auto server=row.substr(tab+1);
                if(server.empty())return false;
                entry.server=server;
            }
            if(newline==std::string_view::npos)break;
            remaining.remove_prefix(newline+1);
        }
        return project_bot_catalog<capacity>({},view()).status==BotCatalogStatus::ready;
    }
    [[nodiscard]] std::span<const OfflineBotTemplateView> view() const noexcept
    {return std::span{entries}.first(count);}
};
bool parse_fd(std::string_view text,int& value) noexcept
{
    const auto r=std::from_chars(text.data(),text.data()+text.size(),value);
    return r.ec==std::errc{}&&r.ptr==text.data()+text.size()&&value>=3;
}
using Queue=ConnectionWorkQueue<bot_capacity,2,bot_capacity,2,2>;
using Reactor=mssv::PlaybackReactor<mssv::NativePlaybackSession,bot_capacity>;
using Lifecycle=NativeBotLifecycle<Queue,Reactor,bot_capacity>;
using Http=NativeHttpLocalPool<8,catalog_body_capacity>;
struct Runtime {
    Lifecycle bots{};
    Http http{};
    NativeServicePoll<Queue,Reactor,Http> poll{http};
    std::array<std::uint8_t,receive_buffer_limit> raw{},scratch{};
};

void report(const char* event) noexcept
{
    std::puts(event);
    std::fflush(stdout);
}

template<class Integer>
bool positive_number(std::string_view text,Integer& number) noexcept
{
    if(text.empty())return false;
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),number);
    return parsed.ec==std::errc{}&&parsed.ptr==text.data()+text.size()&&number>0;
}

bool valid_password_hash(std::string_view text) noexcept
{
    if(text.empty())return true;
    if(text.size()!=28||text.back()!='=')return false;
    return std::ranges::all_of(text.substr(0,27),[](char c){
        return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/';
    });
}

// Validate the service-wide decoder before any autoplay worker or
// transport is started. Never print the launcher-supplied path.
const char* select_ffmpeg() noexcept
{
    const char* decoder="/usr/bin/ffmpeg";
    if(const auto* chosen=std::getenv("MSSV_NATIVE_FFMPEG");chosen&&*chosen)
        decoder=chosen;
    struct stat st{};
    if(decoder[0]!='/'||stat(decoder,&st)!=0||!S_ISREG(st.st_mode)||
        access(decoder,X_OK)!=0)return nullptr;
    return decoder;
}

// Startup-only copy: keep launch command storage alive until connect()
// consumes its borrowed view, then cleanse it before entering the poll loop.
struct PreparedAutoplay {
    sockaddr_in remote{};
    bool modern=false;
    std::array<char,8192> command{};
    std::size_t length=0;
    ~PreparedAutoplay(){OPENSSL_cleanse(command.data(),command.size());}
};

struct Autoplay {
    using Time=Http::Time;
    using Commands=NativeLocalPlaybackCommands<Lifecycle>;
    std::optional<BotRegistration> bot;
    std::unique_ptr<Commands> commands;
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
    std::shared_ptr<const mssv::audio::NativeRemoteMedia> remote_media;
    std::shared_ptr<const mssv::audio::NativeRemoteMedia> icy_media;
    std::shared_ptr<const mssv::audio::NativeHlsMedia> hls_media;
    std::shared_ptr<const mssv::NativeYoutubePluginHandle> youtube_owner;
    std::optional<mssv::NativeAudioResource> youtube_resource;
    std::unique_ptr<mssv::NativeIcyTransport> icy;
    mssv::NativeIcyTransport::Round icy_round{};
    std::optional<Time> icy_launch_deadline;
    Time icy_retry_at{};
    unsigned icy_attempt=0;
    [[nodiscard]] bool has_remote_profile()const noexcept{return remote_media||icy_media||hls_media||youtube_owner;}
#endif
    // The same public identity may be used on separate servers, but never
    // start two profiles with that identity on the same numeric endpoint.
    ClientUid public_uid{};
    std::uint32_t endpoint_address=0;
    std::uint16_t endpoint_port=0;
    std::optional<Time> deadline;
    Time next_probe{};
    std::array<char,4096> input{};
    enum class Input { file,http,https } kind=Input::file;
    const char* ca_file="/etc/ssl/certs/ca-certificates.crt";
    const char* ffmpeg=nullptr;
    bool radio=false;
    bool tagged_events=false;
    bool connected=false,channel_verified=false,produced=false,finishing=false,completed=false;

    void event(const char* marker) const noexcept
    {
        if(tagged_events){
            std::printf("%s bot=%zu\n",marker,bot->id);
            std::fflush(stdout);
        }else{
            report(marker);
        }
    }

    bool configure_media(std::string_view source,std::string_view mode) noexcept
    {
        if(source.empty()||source.size()>=input.size())return false;
        if(source.starts_with("https://"))kind=Input::https;
        else if(source.starts_with("http://"))kind=Input::http;
        else if(source.front()!='/')return false;
        if(!mode.empty()&&mode!="radio")return false;
        radio=mode=="radio";
        if(radio&&kind==Input::file)return false;
        if(kind!=Input::file){
            const auto url=source.substr(kind==Input::https?8:7);
            const auto authority=url.substr(0,url.find_first_of("/?#"));
            if(authority.empty()||authority.find('@')!=std::string_view::npos)return false;
            for(const unsigned char c:source)
                if(c<=0x20||c>=0x7f||c=='\\'||c=='#')return false;
        }
        std::copy(source.begin(),source.end(),input.begin());
        struct stat st{};
        if(kind==Input::https){
            // The service launcher may supply a private trust bundle.
            // The media URL cannot set trust policy.
            if(const auto* bundle=std::getenv("SSL_CERT_FILE");bundle&&*bundle)
                ca_file=bundle;
            return ca_file[0]=='/'&&stat(ca_file,&st)==0&&S_ISREG(st.st_mode);
        }
        return kind!=Input::file||(stat(input.data(),&st)==0&&S_ISREG(st.st_mode));
    }

    Lifecycle::Owner::Start start_media(Lifecycle& bots,Time now,Time launch_deadline)
    {
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
        if(youtube_resource){
            if(!youtube_owner)return Lifecycle::Owner::Start::decoder_failed;
            return bots.start_prepared_media(*bot,now,launch_deadline,ffmpeg,youtube_owner->playback_prepare(*youtube_resource));
        }
#endif
        if(hls_media){
            const auto admitted=hls_media;
            return bots.start_prepared_hls(*bot,now,launch_deadline,ffmpeg,
                [admitted](std::stop_token stop,Time deadline){
                    auto prepared=admitted->prepare(stop,deadline);
                    return prepared.ok()?std::move(prepared.input):mssv::audio::FfmpegDescriptor{};
                });
        }
        if(remote_media){
            const auto admitted=remote_media;
            return bots.start_prepared_media(*bot,now,launch_deadline,ffmpeg,
                [admitted](std::stop_token stop,Time deadline){
                    auto prepared=admitted->prepare(stop,deadline);
                    if(!prepared.ok()){
                        const auto error=prepared.error==mssv::NativeWebError::cancelled||prepared.error==mssv::NativeWebError::timeout?
                            ECANCELED:EACCES;
                        return mssv::audio::PreparedMediaFile{mssv::audio::FfmpegDescriptor{},prepared.format,error};
                    }
                    return mssv::audio::PreparedMediaFile{std::move(prepared.input),prepared.format};
                });
        }
#endif
        mssv::audio::FfmpegArgs args;
        args.reserve(48);
        const auto append=[&](std::initializer_list<const char*> options){
            args.insert(args.end(),options.begin(),options.end());
        };
        append({"-hide_banner","-nostdin","-loglevel","error","-threads","1"});
        if(kind==Input::file){
            append({"-protocol_whitelist","file,pipe"});
        }else{
            append({"-protocol_whitelist",kind==Input::https?"https,tls,tcp":"http,tcp",
                "-rw_timeout","10000000","-icy","1"});
            if(kind==Input::https)
                append({"-tls_verify","1","-ca_file",ca_file});
            if(radio)
                append({"-probesize","65536","-analyzeduration","1000000",
                    "-reconnect","1","-reconnect_streamed","1","-reconnect_at_eof","1",
                    "-reconnect_delay_max","4"});
        }
        append({"-i",input.data(),"-map","0:a:0","-vn","-sn","-dn","-ac","2","-ar","48000",
            "-threads","1","-acodec","pcm_s16le","-f","s16le","pipe:1"});
        return bots.start_media(*bot,now,launch_deadline,ffmpeg,std::move(args));
    }

    bool prepare(int fd,Lifecycle& bots,const char* decoder,
        std::span<const Autoplay> previous,PreparedAutoplay& prepared,
        const std::shared_ptr<const mssv::audio::LocalMediaRoot>& media_root,LocalPlaylistJobs* playlists,
        const std::shared_ptr<const mssv::NativeYoutubePluginHandle>& youtube,std::unique_ptr<YoutubeResolverJobs>& youtube_jobs)
    {
#if !defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
        (void)youtube;
        (void)youtube_jobs;
#endif
        if(!decoder)return false;
        ffmpeg=decoder;
        struct PrivateInput {
            std::array<char,8192> bytes{};
            std::array<char,normal_outgoing_limit-mac_size-header_size(Direction::client_to_server)> command{};
            ~PrivateInput(){
                OPENSSL_cleanse(bytes.data(),bytes.size());
                OPENSSL_cleanse(command.data(),command.size());
            }
        } config;
        const auto size=read_startup_file(fd,config.bytes);
        if(!size||!*size)return false;
        std::string_view remaining(config.bytes.data(),*size);
        const auto read_field=[&](std::string_view& field,bool allow_empty){
            const auto nl=remaining.find('\n');
            if(nl==std::string_view::npos)return false;
            field=remaining.substr(0,nl);
            if((field.empty()&&!allow_empty)||field.find('\0')!=std::string_view::npos||
                field.find('\r')!=std::string_view::npos)return false;
            remaining.remove_prefix(nl+1);
            return true;
        };
        std::array<std::string_view,9> fields{};
        for(auto& field:fields)if(!read_field(field,false))return false;
        const auto& [name,address,port,profile,channel,pin_text,encoded,init_or_fields,source]=fields;
        std::array<std::string_view,7> launch_fields{};
        if(init_or_fields=="fields"){
            for(std::size_t n=0;n<launch_fields.size();++n)
                if(!read_field(launch_fields[n],n>=5))return false;
            if(!valid_password_hash(launch_fields[5])||!valid_password_hash(launch_fields[6]))return false;
        }
        if(!remaining.empty()&&remaining!="radio\n")return false;
        sockaddr_in remote{};
        remote.sin_family=AF_INET;
        std::uint16_t port_number=0;
        std::uint64_t channel_id=0;
        PublicPoint pin{};
        const bool modern=profile=="modern";
        constexpr std::string_view command_prefix="commands ";
        constexpr std::string_view youtube_command_prefix="commands-youtube ";
        const bool youtube_command=source.starts_with(youtube_command_prefix);
        const bool command_mode=source.starts_with(command_prefix)||youtube_command;
        const auto controller=command_mode?source.substr(youtube_command?youtube_command_prefix.size():command_prefix.size()):std::string_view{};
        if((!modern&&profile!="legacy")||!positive_number(port,port_number)||
            !positive_number(channel,channel_id)||!decode_server_pin(pin_text,pin)||
            address.size()>=INET_ADDRSTRLEN)
            return false;
        if(command_mode){
            if(!modern||!media_root||!remaining.empty()||controller.size()!=28||
                !catalog::Uid{std::string(controller)}.valid())return false;
            if(youtube_command){
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
                if(!youtube||std::ranges::any_of(previous,[](const auto& other){return other.has_remote_profile();}))return false;
                youtube_owner=youtube;
                if(!youtube_jobs)youtube_jobs=std::make_unique<YoutubeResolverJobs>(youtube->registry(),
                    [](void*,mssv::NativePlayResource&&)noexcept{return false;},nullptr,mssv::NativeResolverAudioPrepare{},youtube->resolver_load());
                if(youtube_jobs->fd()<0)return false;
#else
                return false;
#endif
            }
        }else if(source.starts_with("youtube ")){
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
            if(!modern||!remaining.empty()||!youtube||std::ranges::any_of(previous,
                [](const auto& other){return other.has_remote_profile();}))return false;
            auto id=mssv::native_utf8_to_utf16(source.substr(8));
            if(!id||!mssv::provider_detail::video_id(*id))return false;
            youtube_owner=youtube;youtube_resource=mssv::NativeAudioResource{std::move(*id),{},u"youtube",{}};
#else
            return false;
#endif
        }else if(source.starts_with("hls ")){
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
            if(!modern||!remaining.empty()||std::ranges::any_of(previous,
                [](const auto& other){return other.has_remote_profile();}))return false;
            auto admitted=mssv::audio::NativeHlsMedia::admit_profile(source);
            if(!admitted)return false;
            hls_media=std::make_shared<const mssv::audio::NativeHlsMedia>(std::move(*admitted));
#else
            return false;
#endif
        }else if(source.starts_with("icy ")){
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
            if(!modern||!remaining.empty()||std::ranges::any_of(previous,
                [](const auto& other){return other.has_remote_profile();}))return false;
            auto admitted=mssv::NativeIcyTransport::admit_profile(source);
            if(!admitted)return false;
            icy_media=std::make_shared<const mssv::audio::NativeRemoteMedia>(std::move(*admitted));
#else
            return false;
#endif
        }else if(source.starts_with("remote ")){
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
            // Bound retained anonymous audio to one remote profile per
            // daemon lifetime, not just one simultaneous download.
            if(!modern||!remaining.empty()||std::ranges::any_of(previous,
                [](const auto& other){return other.has_remote_profile();}))return false;
            auto admitted=mssv::audio::NativeRemoteMedia::admit_profile(source);
            if(!admitted)return false;
            remote_media=std::make_shared<const mssv::audio::NativeRemoteMedia>(std::move(*admitted));
#else
            return false;
#endif
        }else if(!configure_media(source,remaining.empty()?std::string_view{}:"radio"))return false;
        std::array<char,INET_ADDRSTRLEN> host{};
        std::copy(address.begin(),address.end(),host.begin());
        if(inet_pton(AF_INET,host.data(),&remote.sin_addr)!=1)return false;
        remote.sin_port=htons(port_number);
        auto identity=std::make_unique<Identity>();
        IdentityOffsets offsets{};
        if(encoded.size()>512||!identity->import_identity_string(encoded,offsets)||
            !identity->uid(public_uid))return false;
        endpoint_address=remote.sin_addr.s_addr;
        endpoint_port=remote.sin_port;
        if(std::ranges::any_of(previous,[&](const auto& other){
            return other.endpoint_address==endpoint_address&&other.endpoint_port==endpoint_port&&
                other.public_uid==public_uid;
        }))return false;
        std::string_view clientinit=init_or_fields;
        if(init_or_fields=="fields"){
            ClientInitFields payload{};
            payload.nickname=launch_fields[0];
            payload.version=launch_fields[1];
            payload.platform=launch_fields[2];
            payload.version_sign=launch_fields[3];
            payload.default_channel=launch_fields[4];
            payload.default_channel_password_hash=launch_fields[5];
            payload.server_password_hash=launch_fields[6];
            payload.key_offset=offsets.valid;
            payload.hwid={public_uid.data(),public_uid.size()};
            const auto length=build_clientinit_command(payload,config.command);
            if(!length)return false;
            clientinit={config.command.data(),*length};
        }
        if(clientinit.empty()||clientinit.size()>prepared.command.size())return false;
        std::copy(clientinit.begin(),clientinit.end(),prepared.command.begin());
        prepared.length=clientinit.size();
        prepared.remote=remote;
        prepared.modern=modern;
        std::array<char,INET_ADDRSTRLEN+6> display{};
        const auto display_size=std::snprintf(display.data(),display.size(),"%s:%u",
            host.data(),static_cast<unsigned>(port_number));
        if(display_size<=0||static_cast<std::size_t>(display_size)>=display.size())return false;
        const auto now=Time::clock::now();
        bot=bots.create(std::move(identity),pin,ReconnectConfig{},channel_id,name,
            std::string_view(display.data(),static_cast<std::size_t>(display_size)),now,modern);
        if(bot&&command_mode){
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
            if(youtube_command)commands=std::make_unique<Commands>(bots,*bot,std::string(controller),channel_id,media_root,
                ffmpeg,playlists,youtube_jobs.get(),youtube_owner->admission());
            else
#endif
            commands=std::make_unique<Commands>(bots,*bot,std::string(controller),channel_id,media_root,ffmpeg,playlists);
        }
        return bot.has_value();
    }

    bool start(Lifecycle& bots,const PreparedAutoplay& prepared)
    {
        if(!bot||!prepared.length)return false;
        const auto seconds=std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if(seconds<0||static_cast<std::uint64_t>(seconds)>std::numeric_limits<std::uint32_t>::max())
            return false;
        const auto now=Time::clock::now();
        deadline=now+std::chrono::seconds{30};
        const ReconnectLaunch parameters{reinterpret_cast<const sockaddr*>(&prepared.remote),
            sizeof(prepared.remote),
            prepared.modern?ClientHandshakeMode::modern:ClientHandshakeMode::legacy,
            static_cast<std::uint32_t>(seconds),*deadline,
            std::string_view(prepared.command.data(),prepared.length)};
        return bots.connect(*bot,now,parameters);
    }

    bool finish(Lifecycle& bots,Time now)
    {
        finishing=true;
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
        icy.reset();
#endif
        if(commands){commands->cancel_playlist();commands->cancel_youtube();}
        const auto stopped=bots.erase(*bot,now);
        if(stopped==Lifecycle::Stop::pending||stopped==Lifecycle::Stop::busy)return true;
        if(stopped!=Lifecycle::Stop::stopped)return false;
        if(commands)event("MSSV_NATIVE_COMMAND_DISCONNECTED");
        else event(completed?"MSSV_NATIVE_AUTOPLAY_COMPLETED":"MSSV_NATIVE_AUTOPLAY_FAILED");
        bot.reset();
        return true;
    }

#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
    std::span<pollfd> prepare_icy_poll(Time now,int& wait_ms)
    {
        icy_round={};
        if(!bot||!icy_media||finishing)return {};
        if(icy){
            // Decoder stdin backpressure is serviced at most every 20 ms
            // when no other fd wakes the existing common poll.
            wait_ms=std::min(wait_ms,20);
            icy_round=icy->prepare(now,wait_ms);
        }else if(icy_attempt&&now<icy_retry_at){
            const auto ms=std::chrono::ceil<std::chrono::milliseconds>(icy_retry_at-now).count();
            wait_ms=static_cast<int>(std::min<std::int64_t>(wait_ms,ms));
        }
        return icy_round.poll_fds();
    }

    bool retry_icy(Lifecycle& bots,Time now,bool retry)
    {
        icy.reset();icy_launch_deadline.reset();produced=false;
        if(!retry||icy_attempt>=3)return finish(bots,now);
        const auto stopped=bots.stop_media(*bot,now);
        if(stopped!=Lifecycle::Stop::stopped&&stopped!=Lifecycle::Stop::pending)return false;
        icy_retry_at=now+std::chrono::seconds{icy_attempt};
        event("MSSV_NATIVE_ICY_RETRY");
        return true;
    }

    bool service_icy(Lifecycle& bots,Lifecycle::Owner& owner,const OwnedReconnectPlan& plan,Time now)
    {
        using Transport=mssv::NativeIcyTransport;
        using Ingress=mssv::NativeIcyIngress;
        using Start=Lifecycle::Owner::Start;
        if(!icy){
            if(now<icy_retry_at||!owner.media_can_start(now))return refresh_channel(owner,plan,now)||finish(bots,now);
            ++icy_attempt;
            icy=std::make_unique<Transport>(icy_attempt,now);
            if(!icy->start(*icy_media))return retry_icy(bots,now,false);
            icy_launch_deadline=now+std::chrono::seconds{30};
            return true;
        }
        icy->dispatch(icy_round,now);
        now=Time::clock::now();
        if(icy->result()==Transport::Result::failed||icy->result()==Transport::Result::retry)
            return retry_icy(bots,now,icy->result()==Transport::Result::retry);
        if(icy_launch_deadline&&now>=*icy_launch_deadline)return retry_icy(bots,now,true);
        const auto token=owner.token();
        if(!token){
            // A published decoder losing its attachment is not a startup
            // request; never dereference the cleared startup deadline.
            if(!icy_launch_deadline)return retry_icy(bots,now,false);
            if(!owner.media_requested()){
                const auto interval=icy->ingress().interval();
                if(interval&&owner.media_can_start(now)){
                    const auto started=bots.start_icy_media(*bot,now,*icy_launch_deadline,ffmpeg,*interval);
                    if(started!=Start::pending&&started!=Start::not_ready)return retry_icy(bots,now,false);
                }
            }else{
                const auto started=owner.publish_media(now);
                if(started!=Start::pending&&started!=Start::started)return retry_icy(bots,now,false);
                if(started==Start::started)event("MSSV_NATIVE_ICY_PLAYING");
            }
            return refresh_channel(owner,plan,now)||finish(bots,now);
        }
        const auto outcome=bots.reactor().outcome(*token);
        if(!outcome||outcome->state==Reactor::State::failed||outcome->state==Reactor::State::idle||
            outcome->state==Reactor::State::completed)return retry_icy(bots,now,true);
        auto* player=owner.icy_player(*token);
        if(!player)return finish(bots,now);
        const auto drained=icy->ingress().drain(icy_attempt,*player,now);
        if(drained==Ingress::Drain::failed||drained==Ingress::Drain::stale)return retry_icy(bots,now,true);
        icy->resume(Time::clock::now());
        if(!produced&&outcome->player_step.action==mssv::NativePlaybackSession::Action::packet){
            produced=true;icy_launch_deadline.reset();
        }
        return refresh_channel(owner,plan,now)||finish(bots,now);
    }
#endif

    bool service(Lifecycle& bots,Time now)
    {
        if(!bot)return true;
        if(finishing)return finish(bots,now);
        const auto handle=bots.registry().transport(*bot);
        const auto plan=handle?bots.connections().snapshot(*handle,now):std::nullopt;
        if((deadline&&now>=*deadline)||(plan&&plan->phase==ReconnectPhase::stopped))
            return finish(bots,now);
        if(!plan||plan->phase!=ReconnectPhase::connected||!plan->transport){
            if(commands)commands->cancel_youtube();
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
            if(icy_attempt)return finish(bots,now);
#endif
            return true;
        }
        if(!connected){
            connected=true;
            if(!commands)event("MSSV_NATIVE_AUTOPLAY_CONNECTED");
        }
        auto& owner=*bots.playback(*bot);
        if(!owner.guard().permits(plan->epoch)){
            if(commands)commands->cancel_youtube();
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
            if(icy_attempt)return finish(bots,now);
#endif
            return true;
        }
        if(!channel_verified){
            channel_verified=true;
            next_probe=now+std::chrono::seconds{12};
            if(commands){deadline.reset();event("MSSV_NATIVE_COMMAND_READY");}
            else event("MSSV_NATIVE_AUTOPLAY_CHANNEL_VERIFIED");
        }
        if(commands){
            if(!commands->service({*handle,*plan},now))return false;
            return refresh_channel(owner,*plan,now)||finish(bots,now);
        }
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
        if(icy_media){deadline.reset();return service_icy(bots,owner,*plan,now);}
#endif
        const auto token=owner.token();
        if(!token){
            using Start=Lifecycle::Owner::Start;
            if(!owner.media_requested()){
                if(!owner.media_can_start(now))return true;
                const auto launch_deadline=now+std::chrono::seconds{30};
                const auto result=start_media(bots,now,launch_deadline);
                if(result==Start::not_ready)return true;
                if(result!=Start::pending)return finish(bots,now);
                deadline=launch_deadline;
                return true;
            }
            const auto result=owner.publish_media(now);
            if(result==Start::pending)return true;
            if(result!=Start::started)return finish(bots,now);
            deadline=now+std::chrono::seconds{30};
            event("MSSV_NATIVE_AUTOPLAY_PLAYING");
            return true;
        }
        const auto result=bots.reactor().outcome(*token);
        if(!result||result->state==Reactor::State::failed||result->state==Reactor::State::idle)
            return finish(bots,now);
        if(!produced&&result->player_step.action==mssv::NativePlaybackSession::Action::packet){
            produced=true;
            deadline.reset();
        }
        if(result->state==Reactor::State::completed&&!plan->transport->write_interest){
            completed=produced;
            return finish(bots,now);
        }
        return refresh_channel(owner,*plan,now)||finish(bots,now);
    }

    bool refresh_channel(Lifecycle::Owner& owner,const OwnedReconnectPlan& plan,Time now)
    {
        if(now>=next_probe&&!owner.pending()&&!plan.transport->write_interest){
            std::array<char,normal_outgoing_limit> command{};
            switch(owner.request(now,command)){
            case TrackedSendStatus::staged:next_probe=now+std::chrono::seconds{12};break;
            case TrackedSendStatus::busy:break;
            default:return false;
            }
        }
        return true;
    }
};

using CommandRoutes=std::array<Autoplay*,bot_capacity>;
void observe_local_command(void* context,BotRegistration bot,const ConnectionPollItem& item,
    Type lane,std::uint16_t self,const CommandSessionMessage& message,std::string_view wire) noexcept
{
    const auto* profile=(*static_cast<CommandRoutes*>(context))[bot.id];
    if(profile&&profile->bot==bot)profile->commands->observe(item,lane,self,message,wire);
}

bool collect_local_playlists(LocalPlaylistJobs* jobs,short events,const CommandRoutes& routes)
{
    if(!jobs||!events)return true;
    if((events&(POLLERR|POLLHUP|POLLNVAL))||!jobs->drain_wake())return false;
    while(auto result=jobs->take()){
        if(!result->route||result->route>routes.size())continue;
        const auto* profile=routes[result->route-1];
        if(profile&&profile->bot)profile->commands->accept_playlist(std::move(*result));
    }
    return true;
}

bool collect_youtube(YoutubeResolverJobs* jobs,short events,const CommandRoutes& routes)
{
    if(!jobs||!events)return true;
    if((events&(POLLERR|POLLHUP|POLLNVAL))||!jobs->drain_wake())return false;
    while(auto result=jobs->take()){
        if(result->cleanup_failed)return false; // uncertain child cleanup fences the service
        if(!result->route||result->route>routes.size())continue;
        const auto* profile=routes[result->route-1];
        if(profile&&profile->bot&&profile->commands)profile->commands->accept_youtube(std::move(*result));
    }
    return true;
}

int run(int listen_fd,int credential_fd,int read_uid_fd,int templates_fd,int media_dir_fd,int playlist_dir_fd,int youtube_fd,int youtube_plugin_fd,
    std::span<const int> autoplay_fds,bool persistent_store,bool playlist_writable)
{
    Fd listener{listen_fd},secret{credential_fd},grant{read_uid_fd},configuration{templates_fd},media_dir{media_dir_fd};
    Fd playlist_dir{playlist_dir_fd};
    Fd youtube_config{youtube_fd},youtube_module{youtube_plugin_fd};
    std::shared_ptr<const mssv::NativeYoutubePluginHandle> youtube;
    std::array<Fd,bot_capacity> playback{};
    for(std::size_t i=0;i<autoplay_fds.size();++i)playback[i].value=autoplay_fds[i];
    std::shared_ptr<const mssv::audio::LocalMediaRoot> media_root;
    if(media_dir.value>=0){
        media_root=mssv::audio::LocalMediaRoot::adopt(media_dir.value);
        if(!media_root){std::fputs("Invalid local daemon media directory\n",stderr);return 2;}
        (void)::close(media_dir.value);media_dir.value=-1;
    }
    std::shared_ptr<mssv::NativePlaylistStore> playlist_store;
    if(playlist_dir.value>=0){
        if(media_root)playlist_store=std::make_shared<mssv::NativePlaylistStore>(playlist_dir.value);
        if(!playlist_store||!playlist_store->ready()){
            std::fputs("Invalid local daemon playlist directory\n",stderr);return 2;
        }
        (void)::close(playlist_dir.value);playlist_dir.value=-1;
    }
    Credential credentials;
    if(grant.value>=0){
        const bool loaded=persistent_store?credentials.load_store(secret.value,grant.value):
            credentials.load_snapshot(secret.value,grant.value);
        if(!loaded){
            std::fputs(persistent_store?"Invalid local daemon token store or read grant\n":
                "Invalid local daemon token snapshot or read grant\n",stderr);
            return 2;
        }
        (void)::close(grant.value);grant.value=-1;
    }else if(!credentials.load(secret.value))return 2;
    (void)::close(secret.value);secret.value=-1;
    OfflineTemplates templates;
    if(configuration.value>=0){
        if(!templates.load(configuration.value)){
            std::fputs("Invalid local daemon template metadata\n",stderr);
            return 2;
        }
        (void)::close(configuration.value);configuration.value=-1;
        credentials.read_templates=true;
    }
    const auto* decoder=autoplay_fds.empty()?nullptr:select_ffmpeg();
    if(!autoplay_fds.empty()&&!decoder){
        std::fputs("Invalid local daemon FFmpeg executable\n",stderr);
        return 2;
    }
    sigset_t mask{};
    if(sigemptyset(&mask)!=0||sigaddset(&mask,SIGINT)!=0||sigaddset(&mask,SIGTERM)!=0||
        sigprocmask(SIG_BLOCK,&mask,nullptr)!=0)return 2;
    Fd control{signalfd(-1,&mask,SFD_NONBLOCK|SFD_CLOEXEC)};
    if(control.value<0)return 2;
    // Inherited listener is deliberately required; no socket path/port
    // creation and no automatic fallback to an Internet address.
    const int flags=fcntl(listener.value,F_GETFD);
    if(flags<0||fcntl(listener.value,F_SETFD,flags|FD_CLOEXEC)!=0)return 2;
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
    // Global init before worker creation. Lifetime encloses all workers
    // even on startup failure or exception; destruction joins them first.
    struct CurlRuntime {
        bool ready=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;
        ~CurlRuntime(){if(ready)curl_global_cleanup();}
    } curl_runtime;
    if(!curl_runtime.ready){std::fputs("Remote media initialization failed\n",stderr);return 2;}
#endif
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
    if(youtube_config.value>=0){
        std::vector<char> bytes(mssv::NativeYoutubePluginHandle::max_profile_bytes+1);
        std::array<char,mssv::NativeYoutubePluginHandle::max_module_manifest_bytes+1> module{};
        auto size=read_startup_file(youtube_config.value,bytes);
        auto module_size=read_startup_file(youtube_module.value,module);
        if(size&&module_size)youtube=mssv::NativeYoutubePluginHandle::load({module.data(),*module_size},{bytes.data(),*size});
        OPENSSL_cleanse(bytes.data(),bytes.size());
        OPENSSL_cleanse(module.data(),module.size());
        if(!youtube){std::fputs("Invalid local daemon YouTube plugin or owner configuration\n",stderr);return 2;}
        (void)::close(youtube_config.value);youtube_config.value=-1;
        (void)::close(youtube_module.value);youtube_module.value=-1;
    }
#endif
    std::unique_ptr<LocalPlaylistJobs> playlists;
    std::unique_ptr<YoutubeResolverJobs> youtube_jobs;
    if(playlist_store){
        playlists=std::make_unique<LocalPlaylistJobs>(std::move(playlist_store),playlist_writable);
        if(!playlists->ready())return 2;
    }
    auto runtime=std::make_unique<Runtime>();
    if(runtime->bots.queue().wake_error()||
        !runtime->http.adopt_listener(listener.value,geteuid(),std::chrono::milliseconds{5000}))return 2;
    listener.value=-1;
    // Large capacity-dependent startup storage stays off the thread stack.
    auto autoplay=std::make_unique<std::array<Autoplay,bot_capacity>>();
    auto active=std::span{*autoplay}.first(autoplay_fds.size());
    CommandRoutes command_routes{};
    {
        auto prepared=std::make_unique<std::array<PreparedAutoplay,bot_capacity>>();
        // Admit every profile before opening any voice transport.
        for(std::size_t i=0;i<active.size();++i){
            if(!active[i].prepare(playback[i].value,runtime->bots,decoder,active.first(i),(*prepared)[i],
                media_root,playlists.get(),youtube,youtube_jobs)){
                std::fputs("Invalid local daemon autoplay configuration\n",stderr);
                return runtime->bots.shutdown()?2:3;
            }
            (void)::close(playback[i].value);playback[i].value=-1;
            credentials.read_bots[i]=active[i].bot;
            active[i].tagged_events=active.size()>1;
            if(active[i].commands)command_routes[active[i].bot->id]=&active[i];
        }
        for(std::size_t i=0;i<active.size();++i){
            if(!active[i].start(runtime->bots,(*prepared)[i])){
                std::fputs("Local daemon autoplay startup failed\n",stderr);
                return runtime->bots.shutdown()?2:3;
            }
        }
    }
    report("MSSV_NATIVE_DAEMON_LOCAL_READY");
    for(const auto& bot:active)if(!bot.commands)bot.event("MSSV_NATIVE_AUTOPLAY_CONNECTING");
    int status=0;
    for(;;){
        const auto now=Http::Time::clock::now();
        const auto ns=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()).count());
        int wait_ms=1000;
        std::span<pollfd> external;
        pollfd youtube_wake{youtube_jobs?youtube_jobs->fd():-1,POLLIN,0};
        if(youtube_jobs)external=std::span{&youtube_wake,1};
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
        else for(auto& profile:active)if(profile.icy_media){
            external=profile.prepare_icy_poll(now,wait_ms);break;
        }
#endif
        const auto round=runtime->poll.wait(runtime->bots.queue(),runtime->bots.reactor(),now,ns,wait_ms,3,
            runtime->raw,runtime->scratch,control.value,playlists?playlists->fd():-1,external);
        if(round.error){status=3;break;}
        if(round.polled.control_events){
            signalfd_siginfo signal{};
            if(read(control.value,&signal,sizeof(signal))!=static_cast<ssize_t>(sizeof(signal)))status=3;
            break;
        }
        if(!runtime->bots.drive_transport(round,nullptr,nullptr,media_root?&observe_local_command:nullptr,&command_routes)||
            !collect_local_playlists(playlists.get(),runtime->poll.resolver_events(),command_routes)||
            !collect_youtube(youtube_jobs.get(),youtube_wake.revents,command_routes)||
            !std::ranges::all_of(active,[&](auto& bot){
                return !bot.commands||bot.service(runtime->bots,Http::Time::clock::now());
        })||!runtime->bots.run_audio(Http::Time::clock::now())||!std::ranges::all_of(active,[&](auto& bot){
                return bot.commands||bot.service(runtime->bots,Http::Time::clock::now());
        })){
            status=3;break;
        }
        const auto fresh=Http::Time::clock::now();
        const auto snapshot=runtime->bots.registry().list(fresh);
        if(!runtime->poll.finish_http<catalog_capacity>(fresh,false,Credential::lookup,&credentials,
            Credential::right,&credentials,std::span{snapshot.items}.first(snapshot.count),templates.view())){
            status=3;break;
        }
    }
    runtime->poll.discard_http();
    runtime->http.shutdown();
    for(auto& profile:active)if(profile.commands)profile.commands->cancel_youtube();
    if(youtube_jobs)youtube_jobs->shutdown();
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
    for(auto& profile:active)profile.icy.reset();
#endif
    if(!runtime->bots.shutdown())status=3;
    if(!status)
        for(const auto& bot:active)if(bot.bot&&!bot.commands)bot.event("MSSV_NATIVE_AUTOPLAY_CANCELLED");
    if(!status)std::puts("MSSV_NATIVE_DAEMON_LOCAL_STOPPED");
    return status;
}
}
int main(int argc,char** argv)
{
    if(argc==2&&std::string_view(argv[1])=="--help"){
        std::puts("Experimental local daemon: --listener-fd FD (--credential-fd FD | --token-snapshot-fd FD --read-uid-fd FD | --token-store-dir-fd FD --read-uid-fd FD) [--templates-fd FD] [--media-dir-fd FD] [--playlist-dir-fd FD | --playlist-write-dir-fd FD] [--autoplay-fd FD]...");
        std::puts("Use 'commands CONTROLLER_UID' as the media source in a modern profile with --media-dir-fd to receive private !play FILE, !add FILE and !stop commands.");
        std::puts("Use !pause to toggle a confirmed track, or !resume / !play to resume without opening another file.");
        std::puts("Use !next or !previous to select the adjacent authorized track in the current queue; no wrap at its ends.");
        std::puts("Use !seek SECONDS (0-600) on a running local track. Decoder restarts on the same connection.");
        std::puts("Use !volume to query, !volume LEVEL (0-100) to set or !volume +N / !volume -N to adjust a confirmed track. Changes affect newly encoded audio.");
        std::puts("Add --playlist-dir-fd to load local lists with !list queue NAME or !list play NAME [INDEX]. INDEX is zero-based.");
        std::puts("Use --playlist-write-dir-fd to edit named lists: !list create NAME [TITLE], !list add NAME FILE, !list name NAME TITLE, !list item move NAME FROM TO, !list item name NAME INDEX TITLE, !list item delete NAME INDEX, !list clear NAME and !list merge DESTINATION SOURCE. Indices are zero-based.");
        std::puts("!list delete NAME requests permanent deletion; follow its private confirmation prompt.");
#if defined(MSSV_ENABLE_REMOTE_MEDIA_DAEMON)
        std::puts("One modern autoplay profile may use 'remote HTTPS_URL HOST IPV4' for pinned finite audio (4 MiB, 15 seconds, no redirects).");
        std::puts("Alternatively use 'icy HTTPS_MP3_URL HOST IPV4' for pinned live ICY with at most three connection attempts.");
        std::puts("Or 'hls HTTPS_M3U8_URL HOST IPV4' for finite unencrypted MPEG-TS HLS (4 MiB total, no redirects).");
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
        std::puts("Optional YouTube module: --youtube-plugin-fd FD --youtube-profile-fd FD with 'youtube VIDEO_ID' for a pinned finite source.");
        std::puts("Or 'commands-youtube CONTROLLER_UID' with both plugin/profile FDs and --media-dir-fd for private !yt, !play, !add, !search and !seek.");
#else
        std::puts("Optional YouTube plugin loading is disabled in this build.");
#endif
#else
        std::puts("Pinned remote media startup profiles are disabled in this build.");
#endif
        return 0;
    }
    int listener=-1,credential=-1,grant=-1,templates=-1,media_dir=-1,playlist_dir=-1,youtube_fd=-1,youtube_plugin_fd=-1;
    bool playlist_writable=false;
    std::array<int,bot_capacity> autoplay{};
    std::size_t count=0;
    const bool store_mode=argc>=5&&std::string_view(argv[3])=="--token-store-dir-fd";
    const bool snapshot_mode=store_mode||(argc>=5&&std::string_view(argv[3])=="--token-snapshot-fd");
    if(argc<5||argc%2==0||static_cast<std::size_t>(argc)>5+2*(bot_capacity+5+(snapshot_mode?1:0))||
        std::string_view(argv[1])!="--listener-fd"||
        (!snapshot_mode&&std::string_view(argv[3])!="--credential-fd")||
        !parse_fd(argv[2],listener)||!parse_fd(argv[4],credential)||listener==credential){
        std::fputs("Invalid local daemon arguments\n",stderr);return 2;
    }
    for(int i=5;i<argc;i+=2){
        const std::string_view option=argv[i];
        int fd=-1;
        const auto configured=std::span{autoplay}.first(count);
        if(!parse_fd(argv[i+1],fd)||fd==listener||fd==credential||fd==grant||fd==templates||fd==media_dir||fd==playlist_dir||fd==youtube_fd||fd==youtube_plugin_fd||
            std::ranges::find(configured,fd)!=configured.end()){
            std::fputs("Invalid local daemon arguments\n",stderr);return 2;
        }
        if(option=="--read-uid-fd"&&snapshot_mode&&grant<0)grant=fd;
        else if(option=="--templates-fd"&&templates<0)templates=fd;
        else if(option=="--media-dir-fd"&&media_dir<0)media_dir=fd;
#if defined(MSSV_ENABLE_YOUTUBE_PLUGIN)
        else if(option=="--youtube-profile-fd"&&youtube_fd<0)youtube_fd=fd;
        else if(option=="--youtube-plugin-fd"&&youtube_plugin_fd<0)youtube_plugin_fd=fd;
#endif
        else if((option=="--playlist-dir-fd"||option=="--playlist-write-dir-fd")&&playlist_dir<0){
            playlist_dir=fd;playlist_writable=option=="--playlist-write-dir-fd";
        }
        else if(option=="--autoplay-fd"&&count<autoplay.size())autoplay[count++]=fd;
        else {
            std::fputs("Invalid local daemon arguments\n",stderr);return 2;
        }
    }
    if((snapshot_mode&&grant<0)||((youtube_fd>=0)!=(youtube_plugin_fd>=0))){
        std::fputs("Invalid local daemon arguments\n",stderr);return 2;
    }
    try{return run(listener,credential,grant,templates,media_dir,playlist_dir,youtube_fd,youtube_plugin_fd,
        std::span{autoplay}.first(count),store_mode,playlist_writable);}
    catch(...){std::fputs("Local daemon initialization failed\n",stderr);return 3;}
}
