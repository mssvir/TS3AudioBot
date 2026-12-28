// Source fixtures for real bounded shared workers and owner-side commands.
#include "mssv/native_media_service.h"
#include "mssv/native_service_poll.h"
#include "mssv/native_local_playback_commands.h"
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <poll.h>
using namespace mssv;
using namespace std::chrono_literals;

namespace {
using Jobs=NativeResolverJobs<1,4>;
using Owner=NativeMediaCommandOwner<Jobs>;
struct Directory{
    std::string path;int fd=-1;
    Directory(){
        const auto* tmp=std::getenv("TMPDIR");if(!tmp||tmp[0]!='/')tmp="/tmp";
        path=std::string(tmp)+"/mssv-resolver-jobs-XXXXXX";assert(mkdtemp(path.data()));
        fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);assert(fd>=0);
    }
    ~Directory(){
        auto files=native_config_io_detail::entries(fd);
        if(files)for(auto& f:*files)(void)unlinkat(fd,f.c_str(),0);
        (void)close(fd);(void)rmdir(path.c_str());
    }
};
struct Fixture{
    std::atomic<unsigned> retired=0,entered=0;
    std::atomic<bool> wait=false,release=false;
    static bool retire(void* p,NativePlayResource&& resource)noexcept{
        assert(resource.temporary_file&&resource.temporary_file_path==u"fixture-scratch");
        ++static_cast<Fixture*>(p)->retired;return true;
    }
};
NativeAudioResource item(std::u16string_view id){return {ResourceText(id),ResourceText(id),u"fixture",{}};}
std::shared_ptr<const NativeResourceResolver> resolver(Fixture& f){
    auto r=std::make_shared<NativeResourceResolver>();
    NativeResolver p;p.resolver_for=u"fixture";
    p.match_resource=p.match_playlist=[](const auto&,auto){return NativeMatchCertainty::always;};
    p.resource=[&f](const NativeResolveContext& c,std::u16string_view id){
        ++f.entered;
        while(f.wait&&!f.release&&!c.cancelled())std::this_thread::sleep_for(1ms);
        NativePlayResource play{};play.resource=item(id);play.play_uri=u"https://example.invalid/audio";
        if(id==u"temporary"){play.temporary_file=true;play.temporary_file_path=u"fixture-scratch";}
        return NativeResolveResult<NativePlayResource>::success(std::move(play));
    };
    p.by_id=[load=p.resource](const auto& c,const auto& r){return load(c,r.resource_id);};
    p.playlist=[](const auto&,auto){
        NativePlaylist list;list.set_title(u"Fixture");assert(list.add({item(u"one"),{}})==PlaylistEdit::ok);
        return NativeResolveResult<NativePlaylist>::success(std::move(list));
    };
    assert(r->add(std::move(p)));r->seal();return r;
}
template<class Worker>typename Worker::Result take(Worker& jobs){
    auto end=Worker::Clock::now()+3s;
    while(Worker::Clock::now()<end){
        assert(jobs.drain_wake());
        if(auto r=jobs.take())return std::move(*r);
        pollfd fd{jobs.fd(),POLLIN,0};(void)poll(&fd,1,20);
    }
    std::abort();
}
void fixture(){
    Directory dir;Fixture f;Jobs jobs(resolver(f),Fixture::retire,&f);
    NativePlaylistStore store(dir.fd);assert(store.ready());
    NativePlaylistManager queue;NativePlayManager play(queue);
    bool authorized=true;
    Owner owner(jobs,play,store,11,[](auto){return true;},[&](const auto&,auto origin,auto){return authorized&&origin==NativeCommandContext::Origin::teamspeak;});
    NativeCommandDispatcher d;assert(native_register_media_commands(d,owner));d.seal();
    NativeCommandContext ctx;ctx.origin=NativeCommandContext::Origin::teamspeak;
    ctx.invoker_uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";ctx.authorize=[](auto){return true;};
    auto call=[&](auto s){ctx.remaining_complexity=128;return d.execute(s,ctx);};
    assert(call(u"!play track @0:01").ok()&&owner.busy()&&!play.request());
    assert(!call(u"!add second").ok());
    auto r=take(jobs);assert(r.route==11&&r.ok());
    assert(owner.apply(std::move(r))==Owner::Completion::applied&&play.candidate());
    assert(play.candidate()->resource_data().resource_id==u"track");
    assert(play.candidate()->play_info()->resource_owner_uid==u"AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(play.candidate()->play_info()->start_offset->count()==10000000);
    assert(play.stop(true)==NativePlayManager::Outcome::accepted);
    assert(call(u"!list import alpha url").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::applied&&store.read("alpha").list->size()==1);
    assert(call(u"!list add alpha temporary").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::applied&&f.retired==1&&store.read("alpha").list->size()==2);
    assert(call(u"!play temporary").ok());
    assert(owner.apply(take(jobs))==Owner::Completion::resolve_failed&&f.retired==2);
    assert(call(u"!list insert alpha 0 third").ok());
    assert(store.edit("alpha",[](auto& l){l.set_title(u"New");return NativeConfigIo::ok;})==NativeConfigIo::ok);
    assert(owner.apply(take(jobs))==Owner::Completion::stale&&store.read("alpha").list->size()==2);
    assert(call(u"!play denied").ok());authorized=false;
    assert(owner.apply(take(jobs))==Owner::Completion::denied);authorized=true;
    assert(call(u"!play old").ok());assert(play.stop(true)==NativePlayManager::Outcome::accepted);
    assert(owner.apply(take(jobs))==Owner::Completion::stale);
    ctx.origin=NativeCommandContext::Origin::api;assert(!call(u"!play denied").ok());ctx.origin=NativeCommandContext::Origin::teamspeak;
    NativePlaylistItem queued{item(u"one"),{}};auto who=NativeInvokerData::anonymous_user();
    assert(play.play_items(who,std::span(&queued,1))==NativePlayManager::Outcome::accepted);
    assert(owner.pump()&&owner.apply(take(jobs))==Owner::Completion::applied&&play.candidate());
    assert(play.stop(true)==NativePlayManager::Outcome::accepted);
    assert(call(u"!play").ok()&&play.request());
    f.wait=true;
    Jobs::Request req;req.route=22;req.link=u"temporary";req.admit=[](auto){return true;};req.deadline=Jobs::Clock::now()+3s;
    auto before=f.entered.load();auto token=jobs.submit(std::move(req));assert(token);
    auto end=Jobs::Clock::now()+2s;
    while(f.entered==before&&Jobs::Clock::now()<end)std::this_thread::sleep_for(1ms);
    assert(f.entered>before&&!jobs.cancel(*token,11)&&jobs.cancel(*token,22));
    r=take(jobs);assert(r.route==22&&r.error==NativeResolveError::cancelled&&f.retired==3);
    owner.retire();jobs.shutdown();assert(!jobs.cleanup_failed());
}

struct PollQueue{
    struct PollSet {static constexpr std::size_t max_aux_fds=32;};
    struct Iteration {int error=0;struct {short control_events=0;} polled;};
    Iteration run_once(int timeout,std::size_t,std::span<std::uint8_t>,std::span<std::uint8_t>,int,std::span<pollfd> fds){
        Iteration out;if(::poll(fds.data(),fds.size(),timeout)<0)out.error=errno;return out;
    }
};
struct EmptyReactor{
    static constexpr std::size_t capacity=1;
    struct Token{std::size_t slot;};
    struct Interest{bool immediate=false;int read_fd=-1,write_fd=-1;std::optional<std::uint64_t> deadline_ns;};
    std::optional<Token> token_at(std::size_t)const{return {};}
    std::optional<Interest> interest(Token)const{return {};}
    bool notify_io_error(Token,int,int){return false;}
    bool notify_writable(Token,int){return false;}
    bool notify_readable(Token,int){return false;}
};

struct PlaybackPortFixture{
    using Time=Jobs::Clock::time_point;
    enum class Stop {stopped,pending,missing};
    struct Owner {
        enum class Start {not_ready,pending,started,decoder_failed,attach_failed};
        struct Token {std::uint64_t generation;};
        std::optional<Token> attached;
        std::uint64_t request=0;
        bool cleaning=false;
        struct Guard {bool permits(std::uint64_t epoch)const{return epoch==1;}};
        Guard guard()const{return {};}
        bool media_can_start(Time)const{return !request&&!cleaning;}
        std::uint64_t generation=6;
        std::uint64_t position_ns=0;
        unsigned level=100,volume_changes=0;
        bool reject_volume=false;
        std::optional<unsigned> human_volume(Token token)const{
            return attached&&attached->generation==token.generation?std::optional(level):std::nullopt;
        }
        bool set_human_volume(Token token,unsigned value){
            if(!human_volume(token)||value>100||reject_volume)return false;
            level=value;++volume_changes;return true;
        }
        Start publish_media(Time,std::uint64_t position=0){position_ns=position;attached=Token{++generation};return Start::started;}
        std::optional<Token> token()const{return attached;}
        std::uint64_t media_request_id()const{return request;}
    } owner;
    unsigned queued=0,stopped=0;
    std::int64_t file_offset=0;
    Owner::Start start_file_media(ts::BotRegistration,Time,Time,std::string_view,
        audio::FfmpegDescriptor input,audio::FfmpegFileFormat,std::int64_t offset_ms=0){
        assert(input);file_offset=offset_ms;owner.request=++queued;return Owner::Start::pending;
    }
    Owner* playback(ts::BotRegistration){return &owner;}
    Stop stop_media(ts::BotRegistration,Time){++stopped;owner.attached.reset();owner.request=0;return Stop::pending;}
};

struct LocalCommandPortFixture : PlaybackPortFixture {
    struct Registry {
        std::optional<ts::ConnectionPollHandle> transport(ts::BotRegistration)const
        {return ts::ConnectionPollHandle{0,1};}
    } registry_port;
    struct Connections {
        ts::OwnedReconnectPlan plan;
        std::optional<ts::CommandRequest> tracking;
        std::uint32_t serial=0;
        std::vector<std::string> replies;
        std::optional<ts::OwnedReconnectPlan> snapshot(ts::ConnectionPollHandle,Time)const{return plan;}
        ts::TrackedSendResult request(ts::ConnectionPollHandle,std::uint64_t,std::uint64_t,Time,
            std::string_view command,std::span<const ts::CommandField> fields,std::uint64_t token,
            std::uint64_t timeout,std::span<char>)
        {
            if(tracking)return {ts::TrackedSendStatus::busy,{}};
            if(command=="sendtextmessage"){
                assert(fields.size()==3&&fields[0].key=="targetmode"&&fields[0].value=="1"&&
                    fields[1].key=="target"&&fields[1].value=="8"&&fields[2].key=="msg");
                replies.emplace_back(fields[2].value);
            }else assert(command=="clientinfo"&&fields.size()==1&&fields.front().value=="8");
            tracking=ts::CommandRequest{++serial,token,timeout};
            return {ts::TrackedSendStatus::staged,tracking};
        }
    } connection_port;
    struct TransportReactor {
        enum class State {active,idle,failed,completed,paused,blocked};
        struct Outcome {State state;};
        State state=State::active;
        struct Playout {std::uint64_t accepted_packets;};
        std::uint64_t packets=0;
        unsigned pauses=0,resumes=0;
        std::optional<Outcome> outcome(Owner::Token)const{return Outcome{state};}
        std::optional<Playout> playout(Owner::Token)const{return Playout{packets};}
        bool pause(Owner::Token){
            if(state!=State::active&&state!=State::blocked)return false;
            ++pauses;state=State::paused;return true;
        }
        bool resume(Owner::Token){
            if(state!=State::paused)return false;
            ++resumes;state=State::active;return true;
        }
    } audio_port;
    Registry& registry(){return registry_port;}
    Connections& connections(){return connection_port;}
    TransportReactor& reactor(){return audio_port;}
    std::vector<std::string> files_started;
    std::vector<std::int64_t> offsets;
    bool hold_cleanup=false;
    Owner::Start start_local_media(ts::BotRegistration,Time,Time,std::string_view,audio::LocalMediaInput input)
    {
        assert(input.root&&owner.media_can_start(Time{}));
        files_started.push_back(input.file.path());
        offsets.push_back(input.offset_ms);
        owner.request=++queued;
        return Owner::Start::pending;
    }
    Stop stop_media(ts::BotRegistration bot,Time now)
    {
        const auto result=PlaybackPortFixture::stop_media(bot,now);
        owner.cleaning=hold_cleanup;
        return result;
    }
};

void routing(){
    Directory dir1,dir2;Fixture f;Jobs jobs(resolver(f),Fixture::retire,&f);
    NativePlaylistStore store1(dir1.fd),store2(dir2.fd);
    NativePlaylistManager q1,q2;NativePlayManager p1(q1),p2(q2);
    NativeMediaService<Jobs,2> service(jobs);
    auto rights=[](const auto&,auto origin,auto){return origin==NativeCommandContext::Origin::teamspeak;};
    auto admit=[](auto){return true;};
    auto a=service.add(p1,store1,admit,rights),b=service.add(p2,store2,admit,rights);
    assert(a&&b&&*a!=*b&&!service.add(p1,store1,admit,rights));
    const auto actor=NativeInvokerData::anonymous_user();
    auto old=service.find(*a)->submit(Owner::Action::play,actor,NativeCommandContext::Origin::teamspeak,u"cmd.play",u"old");
    assert(old&&service.remove(*a));
    auto c=service.add(p1,store1,admit,rights);assert(c&&*c!=*a);
    auto current=service.find(*c)->submit(Owner::Action::play,actor,NativeCommandContext::Origin::teamspeak,u"cmd.play",u"new");
    assert(current);
    auto other=service.find(*b)->submit(Owner::Action::list_import,actor,NativeCommandContext::Origin::teamspeak,u"cmd.list.import",u"list","alpha");
    assert(other);
    using Http=mssv::ts::NativeHttpLocalPool<2>;
    Http http;mssv::ts::NativeServicePoll<PollQueue,EmptyReactor,Http> poll(http);
    PollQueue queue;EmptyReactor reactor;
    std::array<std::uint8_t,16> raw{},scratch{};
    unsigned seen=0;bool old_stale=false,new_applied=false,list_applied=false;
    const auto end=Jobs::Clock::now()+3s;
    while(seen<3&&Jobs::Clock::now()<end){
        auto r=poll.wait(queue,reactor,Http::Time::clock::now(),0,50,1,raw,scratch,-1,service.fd());
        assert(!r.error&&poll.pending()&&!(poll.resolver_events()&(POLLERR|POLLNVAL|POLLHUP)));
        assert(service.drain([&](auto report){
            ++seen;
            if(report.token==*old)old_stale=report.route==*a&&report.status==Owner::Completion::stale&&!report.actor;
            if(report.token==*current)new_applied=report.route==*c&&report.status==Owner::Completion::applied&&report.actor&&report.origin==NativeCommandContext::Origin::teamspeak;
            if(report.token==*other)list_applied=report.route==*b&&report.status==Owner::Completion::applied;
        }));
        poll.discard_http();
    }
    assert(seen==3&&old_stale&&new_applied&&list_applied);
    assert(p1.candidate()&&p1.candidate()->resource_data().resource_id==u"new"&&!p2.candidate());
    assert(store2.read("alpha").list->size()==1&&!store1.read("alpha").list);
    assert(native_config_io_detail::write_file(dir1.fd,"input.wav","fixture",false)==NativeConfigIo::ok);
    auto file=[&]{return audio::FfmpegDescriptor(openat(dir1.fd,"input.wav",O_RDONLY|O_CLOEXEC|O_NOFOLLOW));};
    PlaybackPortFixture port;
    ts::NativeTransportPlayback playback(port,ts::BotRegistration{0,1},p1,"/trusted/ffmpeg");
    using Result=decltype(playback)::Result;
    const auto now=Jobs::Clock::now();
    bool current_session=true;
    auto admit_session=[&]{return current_session;};
    auto begin=[&]{return playback.begin(p1.ticket(),now,now+3s,file(),audio::FfmpegFileFormat::wav,admit_session);};
    assert(begin()==Result::pending&&port.queued==1);
    current_session=false;
    assert(playback.publish(now)==Result::denied&&port.stopped==1&&!port.owner.attached&&!p1.playing());
    auto resolve_again=[&]{
        assert(p1.move(actor,PlaylistMove::current)==NativePlayManager::Outcome::accepted);
        assert(service.pump(1)==1);
        auto result=take(jobs);
        assert(service.find(*c)->apply(std::move(result))==Owner::Completion::applied&&p1.candidate());
    };
    current_session=true;
    resolve_again();assert(begin()==Result::pending);
    assert(p1.move(actor,PlaylistMove::current)==NativePlayManager::Outcome::accepted);
    const auto replacement=p1.ticket();
    assert(playback.publish(now)==Result::stale&&port.stopped==2&&p1.request()&&p1.ticket()==replacement);
    resolve_again();assert(begin()==Result::pending);
    port.owner.request=999;
    assert(playback.publish(now)==Result::stale&&port.stopped==2&&port.owner.request==999&&!p1.playing());
    port.owner.request=0;
    resolve_again();assert(begin()==Result::pending);
    assert(playback.publish(now)==Result::published&&p1.current()&&port.owner.attached);
    assert(p1.natural_end(6)==NativePlayManager::Outcome::stale);
    assert(p1.natural_end(7)==NativePlayManager::Outcome::accepted);
    assert(playback.stop(now)&&!p1.current()&&port.stopped==3);
    service.retire_all();jobs.shutdown();
}

void local_command_admission(){
    using audio::LocalMediaFile;
    using audio::LocalMediaRoot;
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    constexpr std::string_view play=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!play\sdir/song\sone.wav)";
    constexpr std::string_view stop=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!stop)";
    constexpr std::string_view invalid=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!play\s../other.wav)";
    auto req=ts::parse_local_playback_request(play,uid,7);
    assert(req&&req->client==8&&req->file&&req->file->path()=="dir/song one.wav");
    req=ts::parse_local_playback_request(stop,uid,7);
    assert(req&&req->action==ts::LocalPlaybackRequest::Action::stop&&!req->file);
    req=ts::parse_local_playback_request(invalid,uid,7);
    assert(req&&req->action==ts::LocalPlaybackRequest::Action::invalid_file&&!req->file);
    assert(!ts::parse_local_playback_request(play,uid,8));
    assert(!ts::parse_local_playback_request(play,"BBBBBBBBBBBBBBBBBBBBBBBBBBA=",7));
    for(auto raw:{"/song.wav","../song.wav","music/../song.wav","music//song.wav","http://example.invalid/a.wav",
        "song.m3u8","music\\song.wav","song.wav\n"})assert(!LocalMediaFile::parse(raw));

    Directory root_dir,other;
    auto root=LocalMediaRoot::adopt(root_dir.fd);assert(root);
    assert(native_config_io_detail::write_file(root_dir.fd,"song.wav","inside",false)==NativeConfigIo::ok);
    assert(native_config_io_detail::write_file(other.fd,"other.wav","outside",false)==NativeConfigIo::ok);
    assert(symlinkat((other.path+"/other.wav").c_str(),root_dir.fd,"link.wav")==0);
    assert(linkat(other.fd,"other.wav",root_dir.fd,"hard.wav",0)==0);
    assert(mkfifoat(root_dir.fd,"fifo.wav",0600)==0);
    assert(mkdirat(root_dir.fd,"directory.wav",0700)==0);
    for(auto path:{"hard.wav","link.wav","fifo.wav","directory.wav","missing.wav"})
        assert(!root->open_file(*LocalMediaFile::parse(path)));
    assert(unlinkat(root_dir.fd,"directory.wav",AT_REMOVEDIR)==0);
    auto input=root->open_file(*LocalMediaFile::parse("song.wav"));
    assert(input&&unlinkat(root_dir.fd,"song.wav",0)==0);
    std::array<char,8> bytes{};
    assert(read(input.get(),bytes.data(),bytes.size())==6&&std::string_view(bytes.data(),6)=="inside");

    LocalCommandPortFixture port;
    auto& plan=port.connection_port.plan;
    plan.epoch=1;plan.phase=ts::ReconnectPhase::connected;plan.transport.emplace();
    plan.transport->attempt=1;plan.transport->phase=ts::OwnedConnectionPhase::connected;
    const ts::ConnectionPollItem session{{0,1},plan};
    ts::NativeLocalPlaybackCommands controller(port,ts::BotRegistration{0,1},std::string(uid),42,root,"/trusted/ffmpeg");
    const ts::CommandSessionMessage notification{ts::SessionGateOutput::application,0,{}};
    const auto submit=[&](std::string_view wire){
        controller.observe(session,ts::Type::command,7,notification,wire);
        assert(controller.service(session,Jobs::Clock::now()));
    };
    const auto confirm=[&](std::string_view body,std::uint32_t code){
        auto request=*port.connection_port.tracking;
        if(request.code==code)port.connection_port.tracking.reset();
        request.code=code;
        const ts::ResponseResult response{ts::ResponseInput::completed,request,ts::CommandErrorView{},body};
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,0,response};
        controller.observe(session,ts::Type::command,7,message,"error id=0 msg=ok");
    };
    const auto service=[&]{assert(controller.service(session,Jobs::Clock::now()));};
    const auto next_proof=[&](std::string_view body){
        confirm(body,port.connection_port.tracking->code);
        service();
    };
    constexpr std::string_view in_channel="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    submit(play);
    assert(port.connection_port.serial==1&&!port.queued);
    confirm(in_channel,2);
    assert(controller.service(session,Jobs::Clock::now())&&!port.queued);
    confirm("clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=",1);
    assert(controller.service(session,Jobs::Clock::now())&&!port.queued);
    submit(play);confirm(in_channel,2);
    submit("notifyclientleftview clid=8");
    assert(!port.queued);
    submit(play);confirm(in_channel,3);
    assert(controller.service(session,Jobs::Clock::now())&&port.queued==1&&!port.owner.attached);
    assert(controller.service(session,Jobs::Clock::now())&&port.queued==1&&port.owner.attached);
    assert(port.connection_port.serial==3&&port.connection_port.replies.empty());
    port.audio_port.packets=1;
    service();
    assert(port.connection_port.serial==4&&port.connection_port.replies.empty());
    next_proof(in_channel);
    assert(port.connection_port.replies==std::vector<std::string>{"Playback started."});
    next_proof({}); // Server result for sendtextmessage releases the tracked lane.
    assert(port.connection_port.replies.size()==1);

    submit(stop);next_proof(in_channel);
    assert(port.stopped==1&&!port.owner.attached&&port.connection_port.replies.size()==1);
    next_proof("clid=8 cid=42 client_unique_identifier=BBBBBBBBBBBBBBBBBBBBBBBBBBA=");
    assert(port.connection_port.replies.size()==1);

    submit(invalid);next_proof(in_channel);
    assert(port.connection_port.replies.size()==1);
    confirm(in_channel,port.connection_port.tracking->code);
    submit("notifyclientleftview clid=8");
    assert(port.connection_port.replies.size()==1);

    port.audio_port.packets=0;
    port.audio_port.state=LocalCommandPortFixture::TransportReactor::State::failed;
    submit(play);next_proof(in_channel);
    service();
    assert(port.queued==2&&port.stopped==2&&port.connection_port.replies.size()==1);
    next_proof(in_channel);
    assert(port.connection_port.replies.size()==2&&port.connection_port.replies.back()=="Could not start playback.");
}

void youtube_command_admission(){
    using YJobs=ts::YoutubeResolverJobs;
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    constexpr std::string_view play=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!yt\sabcdefghijk)";
    constexpr std::string_view add=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!add\shttps://youtu.be/abcdefghijk)";
    constexpr std::string_view search=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!search\sfrom\syoutube\sliteral\squery)";
    constexpr std::string_view seek=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!seek\s42)";
    constexpr std::string_view past_end=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!seek\s121)";
    constexpr std::string_view playlist=R"(notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=AAAAAAAAAAAAAAAAAAAAAAAAAAA= msg=!add\shttps://www.youtube.com/playlist?list=PLfixture)";
    constexpr std::string_view row="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    auto parsed=ts::parse_local_playback_request(play,uid,7);assert(parsed&&parsed->youtube==u"abcdefghijk"&&!parsed->file);
    parsed=ts::parse_local_playback_request(add,uid,7);assert(parsed&&parsed->youtube==u"abcdefghijk"&&parsed->action==ts::LocalPlaybackRequest::Action::add);
    parsed=ts::parse_local_playback_request(search,uid,7);assert(parsed&&parsed->query==u"literal query"&&parsed->action==ts::LocalPlaybackRequest::Action::youtube_search);
    parsed=ts::parse_local_playback_request(playlist,uid,7);assert(parsed&&parsed->query==u"https://www.youtube.com/playlist?list=PLfixture"&&
        parsed->action==ts::LocalPlaybackRequest::Action::youtube_playlist_add);
    assert(!ts::parse_local_playback_request(play,"BBBBBBBBBBBBBBBBBBBBBBA=",7));
    Directory dir;auto root=audio::LocalMediaRoot::adopt(dir.fd);assert(root);
    assert(native_config_io_detail::write_file(dir.fd,"fixture.wav","offline bytes",false)==NativeConfigIo::ok);
    auto registry=std::make_shared<NativeResourceResolver>();NativeResolver provider;provider.resolver_for=u"youtube";
    unsigned calls=0;
    provider.by_id=[](const auto&,const auto&){
        assert(false); // combined owner load must perform metadata/media in one continuation
        return NativeResolveResult<NativePlayResource>::failure(NativeResolveError::internal_error);
    };
    provider.restore_link=[](const auto&,const auto& item){return NativeResolveResult<ResourceText>::success(u"https://youtu.be/"+item.resource_id);};
    provider.search=[](const auto&,auto query){
        assert(query==u"literal query");
        std::vector<NativeAudioResource> rows{{u"abcdefghijk",u"Fixture Track",u"youtube",{}},
            {u"12345678901",u"https://example.invalid/?sig=secret",u"youtube",{}}};
        return NativeResolveResult<std::vector<NativeAudioResource>>::success(std::move(rows));
    };
    provider.match_playlist=[](const auto&,auto uri){return uri.starts_with(u"https://www.youtube.com/playlist?list=")?
        NativeMatchCertainty::always:NativeMatchCertainty::never;};
    provider.playlist=[](const auto&,auto uri){
        assert(uri==u"https://www.youtube.com/playlist?list=PLfixture");NativePlaylist list;
        assert(list.add({{u"12345678901",u"Second",u"youtube",{}},{}})==PlaylistEdit::ok);
        return NativeResolveResult<NativePlaylist>::success(std::move(list));
    };
    assert(registry->add(std::move(provider)));registry->seal();
    YJobs jobs(registry,[](void*,NativePlayResource&&)noexcept{return false;},nullptr,{},[&](const auto&,const auto& resource){
        assert(resource.resource_id==u"abcdefghijk"&&resource.audio_type==u"youtube");
        ++calls;
        auto fd=root->open_file(*audio::LocalMediaFile::parse("fixture.wav"));assert(fd);
        auto metadata=resource;metadata.title=u"Fixture Track";
        NativeSongInfo song{};song.length=ResourceTicks{120*10'000'000LL};
        return NativeResolveResult<NativeResolvedMedia>::success({std::move(metadata),std::move(song),
            {std::move(fd),audio::FfmpegFileFormat::wav,0}});
    });
    LocalCommandPortFixture port;auto& plan=port.connection_port.plan;
    plan.epoch=1;plan.phase=ts::ReconnectPhase::connected;plan.transport.emplace();
    plan.transport->attempt=1;plan.transport->phase=ts::OwnedConnectionPhase::connected;
    const ts::ConnectionPollItem session{{0,1},plan};
    ts::NativeLocalPlaybackCommands controller(port,ts::BotRegistration{0,1},std::string(uid),42,root,"/trusted/ffmpeg",nullptr,
        &jobs,[](auto){return true;});
    const auto service=[&]{assert(controller.service(session,YJobs::Clock::now()));};
    const auto submit=[&](auto wire){
        controller.observe(session,ts::Type::command,7,{ts::SessionGateOutput::application,0,{}},wire);service();
    };
    const auto prove=[&](std::uint64_t token,std::string_view body){
        auto request=*port.connection_port.tracking;assert(request.token==token);port.connection_port.tracking.reset();
        ts::ResponseResult response{ts::ResponseInput::completed,request,ts::CommandErrorView{},body};
        controller.observe(session,ts::Type::command,7,{ts::SessionGateOutput::application,0,response},"error id=0 msg=ok");service();
    };
    submit(play);assert(calls==0&&!port.queued);prove(2,row);
    auto result=take(jobs);assert(calls==1&&result.ok()&&result.audio&&result.audio->input&&result.play&&
        result.play->resource.title==u"Fixture Track"&&result.play->play_uri==u"https://youtu.be/abcdefghijk");
    controller.accept_youtube(std::move(result));service();assert(!port.queued);
    prove(5,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");assert(!port.queued); // revoked channel proof
    submit(play);prove(2,row);result=take(jobs);assert(calls==2&&result.ok());
    controller.accept_youtube(std::move(result));service();assert(!port.queued);
    prove(5,row);assert(port.queued==1&&!port.owner.attached);service();assert(port.owner.attached);
    port.audio_port.packets=1;service();prove(3,row);
    assert(port.connection_port.replies.back()=="Playback started.");prove(4,{});
    submit(past_end);prove(2,row);prove(3,row);
    assert(port.connection_port.replies.back()=="Seek position is outside this track."&&port.stopped==0&&calls==2);
    prove(4,{});
    submit(seek);prove(2,row);assert(port.stopped==1&&port.queued==1);
    port.audio_port.packets=0;service();prove(5,row);
    auto sought=take(jobs);assert(sought.ok()&&calls==3);
    controller.accept_youtube(std::move(sought));service();assert(port.queued==1);
    prove(5,row);assert(port.queued==2&&port.file_offset==42000);
    service();assert(port.owner.attached&&port.owner.position_ns==42'000'000'000ULL);
    port.audio_port.packets=1;service();prove(3,row);
    assert(port.connection_port.replies.back()=="Playback started.");prove(4,{});
    submit(search);prove(2,row);auto found=take(jobs);assert(found.ok()&&found.search&&found.search->size()==2);
    controller.accept_youtube(std::move(found));service();prove(3,row);
    assert(port.connection_port.replies.back()=="YouTube results:\nabcdefghijk Fixture Track\n12345678901");
    prove(4,{});
    std::vector<NativeAudioResource> many;
    for(char16_t ch=u'0';ch<=u'9';++ch)many.push_back({u"abcdefghij"+ResourceText(1,ch),ResourceText(64,u'X'),u"youtube",{}});
    auto formatted=ts::format_youtube_search_results(many);
    assert(ts::command_detail::escaped_size(formatted).value_or(1000)<=350);
    for(const auto& item:many)assert(formatted.find(*native_utf16_to_utf8(item.resource_id))!=std::string::npos);
    assert(ts::format_youtube_error(NativeResolveError::authentication_required,"fixture fallback")==
        "YouTube authentication or age verification is required.");
    assert(ts::format_youtube_error(NativeResolveError::network_error,"fixture fallback")=="YouTube network request failed.");
    assert(ts::format_youtube_error(NativeResolveError::provider_error,"fixture fallback")=="fixture fallback");
    submit(playlist);prove(2,row);auto expanded=take(jobs);assert(expanded.ok()&&expanded.playlist&&expanded.playlist->size()==1);
    controller.accept_youtube(std::move(expanded));service();prove(7,row);prove(3,row);
    assert(port.connection_port.replies.back()=="YouTube playlist queued.");prove(4,{});
    jobs.shutdown();
}

void local_queue_continuation(){
    Directory dir;
    auto root=audio::LocalMediaRoot::adopt(dir.fd);assert(root);
    auto store=std::make_shared<NativePlaylistStore>(dir.fd);assert(store->ready());
    NativePlaylist preset;
    assert(preset.add({{u"named-first.wav",{},u"local",{}},{}})==PlaylistEdit::ok);
    NativeAudioResource second{u"named-second.ogg",u"Second",u"media",{}};
    assert(second.add(u"aux",u"ignored"));
    assert(preset.add({std::move(second),{}})==PlaylistEdit::ok);
    assert(store->import(*store->revision(),"preset",preset)==NativeConfigIo::ok);
    NativePlaylist alternate;
    assert(alternate.add({{u"skipped.wav",{},u"local",{}},{}})==PlaylistEdit::ok);
    assert(alternate.add({{u"replacement.ogg",{},u"local",{}},{}})==PlaylistEdit::ok);
    assert(store->import(*store->revision(),"alternate",alternate)==NativeConfigIo::ok);
    auto unsafe=preset;
    assert(unsafe.add({{u"https://example.invalid/remote.ogg",{},u"media",{}},{}})==PlaylistEdit::ok);
    assert(store->import(*store->revision(),"unsafe",unsafe)==NativeConfigIo::ok);
    ts::LocalPlaylistJobs lists(store,true);assert(lists.ready());
    LocalCommandPortFixture port;
    auto& plan=port.connection_port.plan;
    plan.epoch=1;plan.phase=ts::ReconnectPhase::connected;plan.transport.emplace();
    plan.transport->attempt=1;plan.transport->phase=ts::OwnedConnectionPhase::connected;
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    constexpr std::string_view row="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const ts::ConnectionPollHandle handle{0,1};
    ts::NativeLocalPlaybackCommands controller(port,ts::BotRegistration{0,1},std::string(uid),42,root,"/trusted/ffmpeg",&lists);
    const auto service=[&]{assert(controller.service({handle,plan},Jobs::Clock::now()));};
    const auto observe=[&](std::string_view wire){
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,wire.size(),{}};
        controller.observe({handle,plan},ts::Type::command,7,message,wire);
    };
    const auto send=[&](std::string_view command){
        std::string wire="notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=";
        wire+=uid;wire+=" msg=";wire+=command;
        observe(wire);service();
    };
    const auto respond=[&](std::uint64_t token,std::string_view body={}){
        assert(port.connection_port.tracking&&port.connection_port.tracking->token==token);
        const auto request=*port.connection_port.tracking;
        port.connection_port.tracking.reset();
        const ts::ResponseResult response{ts::ResponseInput::completed,request,ts::CommandErrorView{},body.empty()?row:body};
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,0,response};
        controller.observe({handle,plan},ts::Type::command,7,message,"error id=0 msg=ok");
        service();
    };
    const auto flush_reply=[&]{respond(3);respond(4);};
    using State=LocalCommandPortFixture::TransportReactor::State;

    send(R"(!list\squeue\s../preset)");respond(2);flush_reply();
    assert(port.files_started.empty()&&!lists.take());

    send("!pause");respond(2);flush_reply();
    assert(port.audio_port.pauses==0&&port.connection_port.replies.back()=="No confirmed track is available for playback control.");
    send(R"(!play\sone.wav)");respond(2);
    assert(port.files_started==std::vector<std::string>{"one.wav"});
    port.audio_port.packets=1;service();flush_reply();
    send("!pause");respond(2,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(port.audio_port.pauses==0&&!port.connection_port.tracking);
    send("!pause");
    // Simulate a replacement attachment while the clientinfo proof is in flight.
    port.owner.attached->generation=8;
    respond(2);flush_reply();
    assert(port.audio_port.pauses==0);
    port.owner.attached->generation=7;
    port.audio_port.state=State::blocked;
    send("!pause");respond(2);flush_reply();
    assert(port.audio_port.state==State::paused&&port.audio_port.pauses==1&&
        port.connection_port.replies.back()=="Playback paused."&&port.stopped==0);
    send(R"(!add\stwo.ogg)");respond(2);flush_reply();
    assert(port.audio_port.state==State::paused&&port.files_started.size()==1);
    send("!play");respond(2);flush_reply();
    assert(port.audio_port.state==State::active&&port.audio_port.resumes==1&&
        port.connection_port.replies.back()=="Playback resumed.");
    send("!resume");respond(2);flush_reply();
    assert(port.audio_port.resumes==1&&port.connection_port.replies.back()=="Playback is already running.");
    send("!pause");respond(2);flush_reply();
    send("!pause");respond(2);flush_reply();
    assert(port.audio_port.pauses==2&&port.audio_port.resumes==2&&port.stopped==0&&port.files_started.size()==1);
    send(R"(!add\sthree.flac)");respond(2);flush_reply();
    assert(port.files_started.size()==1&&port.connection_port.replies.back()=="Queued for playback.");

    port.hold_cleanup=true;
    port.audio_port.state=State::completed;plan.transport->write_interest=true;
    service();
    assert(port.stopped==0&&port.files_started.size()==1);
    plan.transport->write_interest=false;
    service();service();
    assert(port.stopped==1&&port.owner.cleaning&&port.files_started.size()==1&&!port.connection_port.tracking);

    port.owner.cleaning=false;
    port.audio_port.state=State::active;port.audio_port.packets=0;
    service();
    assert(port.files_started.size()==1);
    respond(5);
    assert(port.files_started.size()==2&&port.files_started.back()=="two.ogg");
    port.audio_port.packets=1;service();flush_reply();

    observe("notifyclientleftview clid=8");
    port.hold_cleanup=false;port.audio_port.state=State::completed;
    service();service();
    assert(port.stopped==2&&port.files_started.size()==2&&!port.connection_port.tracking);

    port.audio_port.state=State::active;port.audio_port.packets=0;
    send(R"(!add\sfour.wav)");respond(2);
    assert(port.files_started.size()==3&&port.files_started.back()=="four.wav");
    port.audio_port.packets=1;service();flush_reply();
    send(R"(!add\sfive.mp3)");respond(2);flush_reply();
    send("!pause");respond(2);flush_reply();
    assert(port.audio_port.state==State::paused);
    send("!stop");respond(2);flush_reply();
    assert(!port.owner.attached);
    port.audio_port.state=State::active;
    service();
    assert(port.stopped==3&&port.files_started.size()==3&&!port.connection_port.tracking);

    send(R"(!play\sintro.wav)");respond(2);
    port.audio_port.packets=1;service();flush_reply();
    send(R"(!list\squeue\spreset)");respond(2);
    auto loaded=take(lists);
    assert(loaded.ok()&&loaded.playlist->size()==2&&loaded.playlist->at(1).resource.audio_type==u"local"&&
        !loaded.playlist->at(1).resource.additional);
    controller.accept_playlist(std::move(loaded));service();
    assert(port.files_started.size()==4&&port.files_started.back()=="intro.wav");
    respond(6);flush_reply();
    assert(port.stopped==3&&port.connection_port.replies.back()=="Playlist queued.");

    port.audio_port.state=State::completed;service();
    port.audio_port.state=State::active;port.audio_port.packets=0;respond(5);
    assert(port.files_started.size()==5&&port.files_started.back()=="named-first.wav");
    port.audio_port.packets=1;service();flush_reply();

    send(R"(!list\splay\sunsafe)");respond(2);
    loaded=take(lists);assert(!loaded.ok()&&loaded.status==NativeConfigIo::invalid&&!loaded.playlist);
    controller.accept_playlist(std::move(loaded));service();flush_reply();
    assert(port.files_started.size()==5&&port.stopped==4&&port.owner.attached);

    send(R"(!list\splay\salternate\s1)");respond(2);
    controller.accept_playlist(take(lists));service();
    assert(port.files_started.size()==5&&port.owner.attached);
    port.hold_cleanup=true;
    respond(6);
    assert(port.stopped==5&&port.owner.cleaning&&!port.owner.attached&&port.files_started.size()==5);
    port.owner.cleaning=false;port.hold_cleanup=false;port.audio_port.packets=0;service();
    assert(port.files_started.size()==6&&port.files_started.back()=="replacement.ogg");
    port.audio_port.packets=1;service();flush_reply();

    send(R"(!list\squeue\spreset)");respond(2);
    controller.accept_playlist(take(lists));service();
    respond(6,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(port.files_started.size()==6&&!port.connection_port.tracking);

    send(R"(!list\squeue\spreset)");respond(2);
    auto late=take(lists);assert(late.ok());
    send("!stop");respond(2);flush_reply();
    controller.accept_playlist(std::move(late));service();
    assert(port.stopped==6&&port.files_started.size()==6&&!port.connection_port.tracking);

    const auto mutate=[&](std::string_view command,NativeConfigIo expected=NativeConfigIo::ok){
        send(command);respond(2);
        auto result=take(lists);
        assert(result.status==expected&&!result.cancelled&&!result.playlist);
        controller.accept_playlist(std::move(result));service();flush_reply();
    };
    mutate(R"(!list\screate\sworking\sFirst\sTitle)");
    mutate(R"(!list\sadd\sworking\sone.wav)");
    mutate(R"(!list\sadd\sworking\stwo.ogg)");
    mutate(R"(!list\sname\sworking\sFinal\sTitle)");
    mutate(R"(!list\sitem\smove\sworking\s1\s0)");
    mutate(R"(!list\sitem\sname\sworking\s0\sSecond\sTrack)");
    mutate(R"(!list\sadd\sworking\sthree.flac)");
    mutate(R"(!list\sitem\sdelete\sworking\s2)");
    assert(port.connection_port.replies.back()=="Playlist saved.");
    mutate(R"(!list\screate\sworking)",NativeConfigIo::exists);
    assert(port.connection_port.replies.back()=="Playlist already exists.");
    send(R"(!list\sadd\sworking\s../outside.wav)");respond(2);flush_reply();
    assert(!lists.take()&&port.files_started.size()==6);
    mutate(R"(!list\sitem\sdelete\sworking\s2)",NativeConfigIo::invalid);
    mutate(R"(!list\sitem\sname\sworking\s9\sWrong)",NativeConfigIo::invalid);
    for(auto invalid:{R"(!list\sitem\sdelete\sworking\s-1)",R"(!list\sitem\sdelete\sworking\s0\s1)",
        R"(!list\sitem\sname\sworking\s0)",R"(!list\sclear\sworking\sextra)"}){
        send(invalid);respond(2);flush_reply();assert(!lists.take());
    }
    mutate(R"(!list\screate\semptyable\sKeep\sTitle)");
    mutate(R"(!list\sadd\semptyable\sone.wav)");
    mutate(R"(!list\sclear\semptyable)");
    assert(port.connection_port.replies.back()=="Playlist saved."&&port.files_started.size()==6);
    mutate(R"(!list\screate\smerged\sMerged)");
    mutate(R"(!list\sadd\smerged\sbase.wav)");
    mutate(R"(!list\smerge\smerged\sworking)");
    mutate(R"(!list\smerge\smerged\sunsafe)",NativeConfigIo::invalid);
    mutate(R"(!list\smerge\sunsafe\sworking)",NativeConfigIo::invalid);
    mutate(R"(!list\smerge\smerged\smissing)",NativeConfigIo::missing);
    send(R"(!list\smerge\smerged\s../working)");respond(2);flush_reply();assert(!lists.take());
    send(R"(!list\smerge\smerged\sworking\sextra)");respond(2);flush_reply();assert(!lists.take());

    // Deletion requires the exact one-shot challenge and a fresh proof.
    const auto prepare_delete=[&](std::string_view id){
        std::string command=R"(!list\sdelete\s)";command+=id;
        send(command);respond(2);
        auto result=take(lists);assert(result.ok()&&result.revision&&!result.playlist);
        const auto token=result.token;
        controller.accept_playlist(std::move(result));service();flush_reply();
        assert(port.connection_port.replies.back()=="Confirm permanent playlist deletion: !list delete "+
            std::string(id)+" confirm "+std::to_string(token));
        return token;
    };
    const auto confirmation=[](std::string_view id,std::uint64_t token){
        return std::string(R"(!list\sdelete\s)")+std::string(id)+R"(\sconfirm\s)"+std::to_string(token);
    };
    send(confirmation("emptyable",1));respond(2);flush_reply();assert(!lists.take());
    auto challenge=prepare_delete("emptyable");
    send(confirmation("working",challenge));respond(2);flush_reply();assert(!lists.take());
    mutate(R"(!list\sname\semptyable\sKeep\sTitle)"); // Any committed store change invalidates the revision.
    mutate(confirmation("emptyable",challenge),NativeConfigIo::invalid);
    assert(port.connection_port.replies.back()=="Could not delete the playlist. Request deletion again.");
    challenge=prepare_delete("emptyable");
    observe("notifyclientleftview clid=8");
    send(confirmation("emptyable",challenge));respond(2);flush_reply();assert(!lists.take());
    mutate(R"(!list\screate\sdisposable)");
    challenge=prepare_delete("disposable");
    mutate(confirmation("disposable",challenge));
    assert(port.connection_port.replies.back()=="Playlist deleted.");
    send(confirmation("disposable",challenge));respond(2);flush_reply();assert(!lists.take());

    lists.shutdown();
    assert(store->read("disposable").status==NativeConfigIo::missing);
    const auto saved=store->read("working");
    assert(saved.list&&saved.list->title()==u"Final Title"&&saved.list->size()==2&&
        saved.list->at(0).resource.resource_id==u"two.ogg"&&saved.list->at(0).resource.title==u"Second Track"&&
        saved.list->at(1).resource.resource_id==u"one.wav");
    const auto cleared=store->read("emptyable");
    assert(cleared.status==NativeConfigIo::ok&&cleared.list&&cleared.list->size()==0&&cleared.list->title()==u"Keep Title");
    const auto merged=store->read("merged");
    assert(merged.list&&merged.list->title()==u"Merged"&&merged.list->size()==3&&
        merged.list->at(0).resource.resource_id==u"base.wav"&&
        merged.list->at(1).resource.resource_id==u"two.ogg"&&merged.list->at(1).resource.title==u"Second Track"&&
        merged.list->at(2).resource.resource_id==u"one.wav");
    const auto revision=store->revision();
    bool erase_checked=false;
    assert(store->erase("emptyable",[&]{erase_checked=true;return false;},revision)==NativeConfigIo::invalid);
    assert(erase_checked&&store->revision()==revision&&store->read("emptyable").list);
    assert(store->erase("emptyable",{},*revision+1)==NativeConfigIo::invalid);
    bool merge_checked=false;
    assert(store->merge("merged","working",[&]{merge_checked=true;return false;})==NativeConfigIo::invalid);
    const auto not_merged=store->read("merged");
    assert(merge_checked&&store->revision()==revision&&not_merged.list&&not_merged.list->size()==3);
    bool publication_checked=false;
    assert(store->edit("working",[](auto& list){list.set_title(u"Unpublished");return NativeConfigIo::ok;},[&]{
        publication_checked=true;return false;
    })==NativeConfigIo::invalid);
    const auto unchanged=store->read("working");
    assert(publication_checked&&store->revision()==revision&&unchanged.list&&unchanged.list->title()==u"Final Title");
    struct stat staged{};
    assert(fstatat(dir.fd,".working.native-next",&staged,AT_SYMLINK_NOFOLLOW)!=0&&errno==ENOENT);

    using Storage=ts::LocalPlaylistJobs::Action;
    ts::LocalPlaylistJobs read_only(store);assert(read_only.ready()&&!read_only.writable());
    assert(!read_only.submit({1,{Storage::create,"blocked"},Jobs::Clock::now()+3s}));
    assert(!read_only.submit({1,{Storage::clear,"working"},Jobs::Clock::now()+3s}));
    assert(!read_only.submit({1,{Storage::remove_item,"working"},Jobs::Clock::now()+3s}));
    assert(!read_only.submit({1,{Storage::item_title,"working",u"Blocked"},Jobs::Clock::now()+3s}));
    ts::LocalPlaylistJobs::Operation merge_op{Storage::merge,"merged"};merge_op.source="working";
    assert(!read_only.submit({1,merge_op,Jobs::Clock::now()+3s}));
    assert(!read_only.submit({1,{Storage::delete_prepare,"working"},Jobs::Clock::now()+3s}));
    ts::LocalPlaylistJobs::Operation erase_op{Storage::erase,"working"};erase_op.expected_revision=revision;
    assert(!read_only.submit({1,erase_op,Jobs::Clock::now()+3s}));
    assert(read_only.submit({1,{Storage::read,"working"},Jobs::Clock::now()+3s}));
    assert(take(read_only).ok());
    read_only.shutdown();

    NativePlaylist nearly_full;
    for(std::size_t i=0;i<NativePlaylist::max_songs-1;++i)
        assert(nearly_full.add({{u"base.wav",{},u"local",{}},{}})==PlaylistEdit::ok);
    assert(store->import(*store->revision(),"nearly-full",nearly_full)==NativeConfigIo::ok);
    const auto before_full=store->revision();
    assert(store->merge("nearly-full","working")==NativeConfigIo::invalid&&store->revision()==before_full);
    const auto still_full=store->read("nearly-full");
    assert(still_full.list&&still_full.list->size()==NativePlaylist::max_songs-1);

    ts::LocalPlaylistJobs publishing(store,true);
    const auto committed=publishing.submit({1,{Storage::create,"committed",u"Committed"},Jobs::Clock::now()+3s});
    assert(committed);
    pollfd done{publishing.fd(),POLLIN,0};
    assert(poll(&done,1,3000)==1&&(done.revents&POLLIN));
    assert(!publishing.cancel(*committed,1));
    const auto publication=take(publishing);
    assert(publication.token==*committed&&publication.ok()&&!publication.cancelled);
}

void local_queue_navigation(){
    Directory dir;
    auto root=audio::LocalMediaRoot::adopt(dir.fd);assert(root);
    LocalCommandPortFixture port;
    auto& plan=port.connection_port.plan;
    plan.epoch=1;plan.phase=ts::ReconnectPhase::connected;plan.transport.emplace();
    plan.transport->attempt=1;plan.transport->phase=ts::OwnedConnectionPhase::connected;
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    constexpr std::string_view row="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const ts::ConnectionPollHandle handle{0,1};
    ts::NativeLocalPlaybackCommands controller(port,ts::BotRegistration{0,1},std::string(uid),42,root,"/trusted/ffmpeg");
    const auto service=[&]{assert(controller.service({handle,plan},Jobs::Clock::now()));};
    const auto observe=[&](std::string_view wire){
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,wire.size(),{}};
        controller.observe({handle,plan},ts::Type::command,7,message,wire);
    };
    const auto send=[&](std::string_view command){
        std::string wire="notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=";
        wire+=uid;wire+=" msg=";wire+=command;observe(wire);service();
    };
    const auto respond=[&](std::uint64_t token,std::string_view body={}){
        assert(port.connection_port.tracking&&port.connection_port.tracking->token==token);
        const auto request=*port.connection_port.tracking;
        port.connection_port.tracking.reset();
        const ts::ResponseResult response{ts::ResponseInput::completed,request,ts::CommandErrorView{},body.empty()?row:body};
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,0,response};
        controller.observe({handle,plan},ts::Type::command,7,message,"error id=0 msg=ok");service();
    };
    const auto flush_reply=[&]{respond(3);respond(4);};
    using State=LocalCommandPortFixture::TransportReactor::State;
    send(R"(!play\sone.wav)");respond(2);
    port.audio_port.packets=1;service();flush_reply();
    send(R"(!add\stwo.ogg)");respond(2);flush_reply();
    send(R"(!add\sthree.flac)");respond(2);flush_reply();
    send("!previous");respond(2);flush_reply();
    assert(port.stopped==0&&port.connection_port.replies.back()=="No previous track.");
    send("!next");respond(2,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(port.stopped==0&&!port.connection_port.tracking);
    send("!next");
    port.owner.attached->generation=99;
    respond(2);flush_reply();
    assert(port.stopped==0&&port.files_started.size()==1);
    port.owner.attached->generation=7;
    send("!pause");respond(2);flush_reply();
    assert(port.audio_port.state==State::paused);
    port.hold_cleanup=true;
    send("!next");respond(2);
    assert(port.stopped==1&&port.owner.cleaning&&!port.owner.attached&&
        port.files_started.size()==1&&!port.connection_port.tracking);
    service();
    assert(port.files_started.size()==1);
    port.owner.cleaning=false;port.hold_cleanup=false;
    port.audio_port.state=State::active;port.audio_port.packets=0;service();
    respond(5);
    assert(port.files_started.size()==2&&port.files_started.back()=="two.ogg");
    port.audio_port.packets=1;service();flush_reply();
    assert(port.owner.attached->generation==8);

    // Revisit an earlier index; its grant must still be valid and freshly proven.
    send("!previous");respond(2);
    port.audio_port.packets=0;
    respond(5);
    assert(port.files_started.size()==3&&port.files_started.back()=="one.wav");
    port.audio_port.packets=1;service();flush_reply();
    assert(port.owner.attached->generation==9);

    // Natural EOF after backwards navigation advances the same cursor.
    port.audio_port.state=State::completed;service();
    port.audio_port.state=State::active;port.audio_port.packets=0;respond(5);
    assert(port.files_started.size()==4&&port.files_started.back()=="two.ogg");
    port.audio_port.packets=1;service();flush_reply();
    send("!next");respond(2);
    port.audio_port.packets=0;respond(5);
    assert(port.files_started.size()==5&&port.files_started.back()=="three.flac");
    port.audio_port.packets=1;service();flush_reply();
    const auto stopped=port.stopped;
    send("!next");respond(2);flush_reply();
    assert(port.stopped==stopped&&port.connection_port.replies.back()=="No next track.");
    observe("notifyclientleftview clid=8");
    send("!previous");respond(2);flush_reply();
    assert(port.stopped==stopped&&port.files_started.size()==5&&
        port.connection_port.replies.back()=="The selected track is no longer authorized.");
    send("!stop");respond(2);flush_reply();
    assert(!port.owner.attached&&port.files_started.size()==5);
}

void local_seek(){
    using audio::FfmpegFileFormat;
    auto argv=audio::ffmpeg_file_pipe_args(FfmpegFileFormat::mp3,42000);
    assert(argv);
    const auto input=std::ranges::find(*argv,"-i");
    const auto seek=std::ranges::find(*argv,"-ss");
    assert(input!=argv->end()&&seek!=argv->end()&&input<seek&&*(seek+1)=="00:00:42.000"&&argv->back()=="pipe:1");
    assert(!audio::ffmpeg_file_pipe_args(FfmpegFileFormat::wav,-1));
    assert(!audio::ffmpeg_file_pipe_args(FfmpegFileFormat::wav,600001));
    Directory dir;
    auto root=audio::LocalMediaRoot::adopt(dir.fd);assert(root);
    LocalCommandPortFixture port;
    auto& plan=port.connection_port.plan;
    plan.epoch=1;plan.phase=ts::ReconnectPhase::connected;plan.transport.emplace();
    plan.transport->attempt=1;plan.transport->phase=ts::OwnedConnectionPhase::connected;
    constexpr std::string_view uid="AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    constexpr std::string_view row="clid=8 cid=42 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const ts::ConnectionPollHandle handle{0,1};
    ts::NativeLocalPlaybackCommands controller(port,ts::BotRegistration{0,1},std::string(uid),42,root,"/trusted/ffmpeg");
    const auto service=[&]{assert(controller.service({handle,plan},Jobs::Clock::now()));};
    const auto send=[&](std::string_view command){
        std::string wire="notifytextmessage targetmode=1 target=7 invokerid=8 invokername=admin invokeruid=";
        wire+=uid;wire+=" msg=";wire+=command;
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,wire.size(),{}};
        controller.observe({handle,plan},ts::Type::command,7,message,wire);service();
    };
    const auto respond=[&](std::uint64_t token,std::string_view body={}){
        assert(port.connection_port.tracking&&port.connection_port.tracking->token==token);
        const auto request=*port.connection_port.tracking;
        port.connection_port.tracking.reset();
        const ts::ResponseResult response{ts::ResponseInput::completed,request,ts::CommandErrorView{},body.empty()?row:body};
        const ts::CommandSessionMessage message{ts::SessionGateOutput::application,0,response};
        controller.observe({handle,plan},ts::Type::command,7,message,"error id=0 msg=ok");service();
    };
    const auto flush=[&]{respond(3);respond(4);};
    using State=LocalCommandPortFixture::TransportReactor::State;
    send("!volume");respond(2);flush();
    assert(port.owner.volume_changes==0&&port.connection_port.replies.back()=="No confirmed track is available for playback control.");
    send(R"(!play\sone.wav)");respond(2);
    port.audio_port.packets=1;service();flush();
    send("!volume");respond(2);flush();
    assert(port.connection_port.replies.back()=="Current volume: 100%.");
    send(R"(!volume\s50)");respond(2);flush();
    assert(port.owner.level==50&&port.owner.volume_changes==1&&port.connection_port.replies.back()=="Volume set to 50%.");
    send(R"(!volume\s+20)");respond(2);flush();
    send(R"(!volume\s-10)");respond(2);flush();
    assert(port.owner.level==60&&port.owner.volume_changes==3);
    for(auto invalid:{R"(!volume\s101)",R"(!volume\s1.5)",R"(!volume\s+)",R"(!volume\s60\s0)",R"(!volume\s+50)",R"(!volume\s-61)"}){
        send(invalid);respond(2);flush();assert(port.owner.level==60&&port.owner.volume_changes==3);
    }
    send(R"(!volume\s0)");respond(2,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(port.owner.level==60&&!port.connection_port.tracking);
    send(R"(!volume\s0)");port.owner.attached->generation=99;
    respond(2);flush();assert(port.owner.level==60);
    port.owner.attached->generation=7;
    port.owner.reject_volume=true;
    send(R"(!volume\s0)");respond(2);flush();
    assert(port.owner.level==60&&port.connection_port.replies.back()=="Could not change volume.");
    port.owner.reject_volume=false;
    send(R"(!add\stwo.ogg)");respond(2);flush();
    for(auto invalid:{R"(!seek\s601)",R"(!seek\s-1)",R"(!seek\s42\sanything)"}){
        send(invalid);respond(2);flush();assert(port.stopped==0);
    }
    send(R"(!seek\s42)");respond(2,"clid=8 cid=43 client_unique_identifier=AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    assert(port.stopped==0&&!port.connection_port.tracking);
    send("!pause");respond(2);flush();
    send(R"(!volume\s0)");respond(2);flush();
    assert(port.owner.level==0&&port.audio_port.state==State::paused&&port.files_started.size()==1);
    send("!volume");respond(2);flush();assert(port.connection_port.replies.back()=="Current volume: 0%.");
    send(R"(!volume\s+40)");respond(2);flush();
    assert(port.owner.level==40&&port.audio_port.state==State::paused&&port.stopped==0);
    send(R"(!seek\s42)");respond(2);flush();assert(port.stopped==0);
    send("!resume");respond(2);flush();
    port.hold_cleanup=true;
    send(R"(!seek\s42)");respond(2);
    assert(port.stopped==1&&port.owner.cleaning&&port.files_started.size()==1);
    service();assert(port.files_started.size()==1);
    port.hold_cleanup=false;port.owner.cleaning=false;port.audio_port.packets=0;service();
    respond(5);
    assert(port.files_started.size()==2&&port.files_started.back()=="one.wav"&&port.offsets.back()==42000);
    service();assert(port.owner.position_ns==42'000'000'000ull&&port.owner.level==40);
    port.audio_port.packets=1;service();flush();
    port.audio_port.state=State::completed;service();
    port.audio_port.state=State::active;port.audio_port.packets=0;respond(5);
    assert(port.files_started.size()==3&&port.files_started.back()=="two.ogg"&&port.offsets.back()==0);
    service();assert(port.owner.position_ns==0&&port.owner.level==40);
    port.audio_port.packets=1;service();flush();
    send("!volume");respond(2);flush();assert(port.connection_port.replies.back()=="Current volume: 40%.");
    send("!stop");respond(2);flush();
    send(R"(!volume\s70)");respond(2);flush();assert(port.owner.level==40);
}

}
int main(){fixture();routing();local_command_admission();youtube_command_admission();local_queue_continuation();local_queue_navigation();local_seek();}
