// Licensed under OSL-3.0. Opt-in playback commands for one pinned TS bot.
#pragma once
#include "mssv/native_local_named_playlists.h"
#include "mssv/native_transport_playback.h"
#include "mssv/native_resolver_jobs.h"
#include "mssv/native_youtube_provider.h"
#include "mssv/ts_text_message.h"
#include <deque>

namespace mssv::ts {
using YoutubeResolverJobs=NativeResolverJobs<1,8>;
struct LocalPlaybackRequest {
    enum class Action {play,add,stop,invalid_file,list_play,list_queue,list_edit,invalid_list,pause,resume,next,previous,seek,invalid_seek,volume,invalid_volume,youtube_search,invalid_search,youtube_playlist_play,youtube_playlist_add};
    struct Selection {LocalPlaylistJobs::Operation operation;std::size_t index=0;};
    std::uint16_t client;
    Action action;
    std::optional<audio::LocalMediaFile> file;
    std::optional<Selection> playlist{};
    std::int64_t offset_ms=0;
    std::optional<int> volume{};
    bool relative_volume=false;
    std::optional<ResourceText> youtube{};
    std::optional<ResourceText> query{};
};

// The caller passes only authenticated application messages. This checks
// the private target and immutable launcher grant before interpreting text.
[[nodiscard]] inline std::optional<LocalPlaybackRequest> parse_local_playback_request(
    std::string_view wire,std::string_view controller,std::uint16_t self)
{
    const auto text=parse_text_message(wire);
    if(!self||controller.size()!=28||!text||text->target_mode!=TextMessageTarget::private_client||
        text->target_client_id!=self||text->invoker_id==self||!text->invoker_uid||text->return_code)return {};
    std::array<char,28> uid{};
    const auto uid_size=unescape_command_value(*text->invoker_uid,uid);
    if(uid_size!=uid.size()||std::string_view(uid.data(),uid.size())!=controller)return {};
    constexpr std::string_view play="!play ";
    std::array<char,64+4*256> command{};
    const auto size=unescape_command_value(text->message,command);
    if(!size)return {};
    const std::string_view value(command.data(),*size);
    using Action=LocalPlaybackRequest::Action;
    constexpr std::string_view search_prefix="!search from youtube";
    if(value==search_prefix||value.starts_with("!search from youtube ")){
        LocalPlaybackRequest request{text->invoker_id,Action::invalid_search,{}};
        if(value.size()>search_prefix.size()+1){
            auto query=native_utf8_to_utf16(value.substr(search_prefix.size()+1));
            if(query&&!query->empty()&&query->size()<=256&&std::ranges::all_of(*query,[](char16_t ch){return ch>=32&&ch!=127;})&&
                std::ranges::any_of(*query,[](char16_t ch){return ch>32;})){
                request.action=Action::youtube_search;request.query=std::move(query);
            }
        }
        return request;
    }
    if(value=="!stop")return LocalPlaybackRequest{text->invoker_id,Action::stop,{}};
    if(value=="!pause")return LocalPlaybackRequest{text->invoker_id,Action::pause,{}};
    if(value=="!next")return LocalPlaybackRequest{text->invoker_id,Action::next,{}};
    if(value=="!previous")return LocalPlaybackRequest{text->invoker_id,Action::previous,{}};
    if(value=="!play"||value=="!resume")return LocalPlaybackRequest{text->invoker_id,Action::resume,{}};
    if(value=="!add")return LocalPlaybackRequest{text->invoker_id,Action::invalid_file,{}};
    if(value=="!seek"||value.starts_with("!seek ")){
        const auto seconds=value.size()>6?
            client_event_detail::decimal<std::uint64_t>(value.substr(6)):std::nullopt;
        if(!seconds||*seconds>static_cast<std::uint64_t>(audio::local_seek_max_ms/1000))
            return LocalPlaybackRequest{text->invoker_id,Action::invalid_seek,{}};
        return LocalPlaybackRequest{text->invoker_id,Action::seek,{},{},static_cast<std::int64_t>(*seconds)*1000};
    }
    if(value=="!volume")return LocalPlaybackRequest{text->invoker_id,Action::volume,{}};
    if(value.starts_with("!volume ")){
        auto number=value.substr(8);
        const bool relative=!number.empty()&&(number.front()=='+'||number.front()=='-');
        const bool negative=relative&&number.front()=='-';
        if(relative)number.remove_prefix(1);
        const auto level=client_event_detail::decimal<unsigned>(number);
        if(!level||*level>100||number.empty()||
            !std::ranges::all_of(number,[](char c){return c>='0'&&c<='9';}))
            return LocalPlaybackRequest{text->invoker_id,Action::invalid_volume,{}};
        LocalPlaybackRequest request{text->invoker_id,Action::volume,{}};
        request.volume=negative?-static_cast<int>(*level):static_cast<int>(*level);
        request.relative_volume=relative;
        return request;
    }
    constexpr std::string_view add="!add ";
    const auto youtube_id=[](std::string_view raw,bool bare)->std::optional<ResourceText>{
        auto value=native_utf8_to_utf16(raw);if(!value)return {};
        if(bare&&provider_detail::video_id(*value))return value;
        if(!value->starts_with(u"https://"))return {};
        return provider_detail::yt_id(*value);
    };
    if(value=="!yt"||value.starts_with("!yt ")){
        LocalPlaybackRequest request{text->invoker_id,Action::invalid_file,{}};
        if(value.size()>4)request.youtube=youtube_id(value.substr(4),true);
        if(request.youtube)request.action=Action::play;
        return request;
    }
    const auto prefix=value.starts_with(play)?play:value.starts_with(add)?add:std::string_view{};
    if(!prefix.empty()){
        const auto action=prefix==play?Action::play:Action::add;
        const auto source=value.substr(prefix.size());
        constexpr std::string_view playlist_prefix="https://www.youtube.com/playlist?list=";
        if(source.starts_with(playlist_prefix)){
            LocalPlaybackRequest request{text->invoker_id,Action::invalid_file,{}};
            auto id=native_utf8_to_utf16(source.substr(playlist_prefix.size()));
            if(id&&provider_detail::slug(*id,256)){
                request.action=prefix==play?Action::youtube_playlist_play:Action::youtube_playlist_add;
                request.query=u"https://www.youtube.com/playlist?list="+*id;
            }
            return request;
        }
        if(auto id=youtube_id(source,false)){
            LocalPlaybackRequest request{text->invoker_id,action,{}};request.youtube=std::move(id);return request;
        }
        auto file=audio::LocalMediaFile::parse(source);
        return LocalPlaybackRequest{text->invoker_id,file?action:Action::invalid_file,std::move(file)};
    }
    const LocalPlaybackRequest invalid{text->invoker_id,Action::invalid_list,{}};
    using Storage=LocalPlaylistJobs::Action;
    struct Syntax {std::string_view prefix;Action action;Storage storage;};
    constexpr Syntax syntax[]{
        {"!list play",Action::list_play,Storage::read},{"!list queue",Action::list_queue,Storage::read},
        {"!list create",Action::list_edit,Storage::create},{"!list add",Action::list_edit,Storage::append},
        {"!list name",Action::list_edit,Storage::title},{"!list item move",Action::list_edit,Storage::move},
        {"!list item delete",Action::list_edit,Storage::remove_item},
        {"!list item name",Action::list_edit,Storage::item_title},{"!list clear",Action::list_edit,Storage::clear},
        {"!list merge",Action::list_edit,Storage::merge},{"!list delete",Action::list_edit,Storage::delete_prepare}};
    const auto* matched=std::ranges::find_if(syntax,[value](const Syntax& entry){
        return value.starts_with(entry.prefix)&&(value.size()==entry.prefix.size()||value[entry.prefix.size()]==' ');
    });
    if(matched==std::end(syntax))return {};
    if(value.size()==matched->prefix.size())return invalid;
    const auto args=value.substr(matched->prefix.size()+1);
    const auto space=args.find(' ');
    const auto id=args.substr(0,space);
    const auto tail=space==args.npos?std::string_view{}:args.substr(space+1);
    if(!native_config_io_detail::name_ok(id)||(space!=args.npos&&tail.empty()))return invalid;

    LocalPlaylistJobs::Operation operation{matched->storage,std::string(id)};
    std::size_t index=0;
    const auto position=[](std::string_view token)->std::optional<std::size_t>{
        const auto parsed=client_event_detail::decimal<std::size_t>(token);
        return parsed&&*parsed<NativePlaylist::max_songs?parsed:std::nullopt;
    };
    const auto parse_title=[](std::string_view raw)->std::optional<ResourceText>{
        if(raw.empty())return {};
        auto title=native_utf8_to_utf16(raw);
        if(!title||title->size()>NativePlaylist::max_title||
            std::ranges::any_of(*title,[](char16_t c){return c<32||c==127;}))return {};
        return title;
    };
    switch(operation.action){
    case Storage::read:
        if(!tail.empty()){
            const auto parsed=position(tail);
            if(matched->action!=Action::list_play||!parsed)return invalid;
            index=*parsed;
        }
        break;
    case Storage::create:
    case Storage::title:{
        if(operation.action==Storage::title&&tail.empty())return invalid;
        auto title=parse_title(tail.empty()?id:tail);
        if(!title)return invalid;
        operation.title=std::move(*title);
        break;
    }
    case Storage::append:
        operation.file=audio::LocalMediaFile::parse(tail);
        if(!operation.file)return invalid;
        break;
    case Storage::move:{
        const auto split=tail.find(' ');
        if(split==tail.npos)return invalid;
        const auto from=position(tail.substr(0,split)),to=position(tail.substr(split+1));
        if(!from||!to)return invalid;
        operation.from=*from;operation.to=*to;
        break;
    }
    case Storage::remove_item:{
        const auto at=position(tail);
        if(!at)return invalid;
        operation.from=*at;
        break;
    }
    case Storage::item_title:{
        const auto split=tail.find(' ');
        if(split==tail.npos)return invalid;
        const auto at=position(tail.substr(0,split));
        auto title=parse_title(tail.substr(split+1));
        if(!at||!title)return invalid;
        operation.from=*at;operation.title=std::move(*title);
        break;
    }
    case Storage::clear:
        if(!tail.empty())return invalid;
        break;
    case Storage::merge:
        if(!native_config_io_detail::name_ok(tail))return invalid;
        operation.source=std::string(tail);
        break;
    case Storage::delete_prepare:
        if(!tail.empty()){
            constexpr std::string_view confirm="confirm ";
            if(!tail.starts_with(confirm))return invalid;
            const auto code=client_event_detail::decimal<std::uint64_t>(tail.substr(confirm.size()));
            if(!code||!*code)return invalid;
            operation.action=Storage::erase;operation.confirmation=*code;
        }
        break;
    case Storage::erase:return invalid; // Only the explicit confirmation syntax selects it.
    }
    return LocalPlaybackRequest{text->invoker_id,matched->action,{},
        LocalPlaybackRequest::Selection{std::move(operation),index}};
}

[[nodiscard]] inline std::string_view format_youtube_error(NativeResolveError error,std::string_view fallback)noexcept{
    switch(error){
    case NativeResolveError::provider_timeout:return "YouTube request timed out.";
    case NativeResolveError::not_found:return "YouTube resource is unavailable or private.";
    case NativeResolveError::authentication_required:return "YouTube authentication or age verification is required.";
    case NativeResolveError::no_playable_format:return "No playable YouTube format was found.";
    case NativeResolveError::network_error:return "YouTube network request failed.";
    default:return fallback;
    }
}

// Small, unfragmented private TeamSpeak reply. Canonical IDs are the only
// links/identifiers published; title snippets are optional display text.
[[nodiscard]] inline std::string format_youtube_search_results(std::span<const NativeAudioResource> rows){
    constexpr std::size_t escaped_cap=350;
    std::string text="YouTube results:";
    std::array<const NativeAudioResource*,10> selected{};
    std::size_t count=0;
    for(const auto& item:rows){
        if(count==selected.size())break;
        if(item.audio_type!=u"youtube"||!provider_detail::video_id(item.resource_id))continue;
        selected[count++]=&item;
    }
    if(!count)return "No YouTube results.";
    // Reserve room for every canonical ID (11 bytes) and its escaped newline.
    auto remaining=escaped_cap-*command_detail::escaped_size(text)-13*count;
    for(std::size_t i=0;i<count;++i){
        const auto& item=*selected[i];
        auto id=native_utf16_to_utf8(item.resource_id);if(!id)continue;
        std::string row="\n"+*id;
        if(item.title&&!item.title->empty()&&std::ranges::all_of(*item.title,[](char16_t c){
            return c>=32&&c!=127&&c!=u'['&&c!=u']'&&c!=u'\\'&&c!=u'?'&&c!=u'&'&&c!=u'=';
        })&&item.title->find(u"://")==ResourceText::npos){
            auto title=native_utf16_to_utf8(*item.title);
            if(title&&!title->empty()){
                auto limit=std::min<std::size_t>(24,title->size());
                while(limit<title->size()&&(static_cast<unsigned char>((*title)[limit])&0xc0)==0x80)--limit;
                auto extra=" "+title->substr(0,limit);auto escaped=command_detail::escaped_size(extra);
                if(escaped&&*escaped<=remaining){row+=extra;remaining-=*escaped;}
            }
        }
        text+=row;
    }
    return text;
}

template<class Lifecycle>
class NativeLocalPlaybackCommands {
public:
    using Time=typename Lifecycle::Time;
    // The optional service-wide playlist worker outlives its controllers.
    NativeLocalPlaybackCommands(Lifecycle& bots,BotRegistration bot,std::string controller,std::uint64_t channel,
        std::shared_ptr<const audio::LocalMediaRoot> root,std::string executable,LocalPlaylistJobs* playlists=nullptr,
        YoutubeResolverJobs* youtube=nullptr,std::function<bool(std::u16string_view)> youtube_admit={})
        :bots_(bots),bot_(bot),controller_(std::move(controller)),channel_(channel),root_(std::move(root)),
         playback_(bots,bot,play_,std::move(executable)),playlists_(playlists),youtube_(youtube),youtube_admit_(std::move(youtube_admit)){}
    NativeLocalPlaybackCommands(const NativeLocalPlaybackCommands&)=delete;
    NativeLocalPlaybackCommands& operator=(const NativeLocalPlaybackCommands&)=delete;
    ~NativeLocalPlaybackCommands(){cancel_playlist();cancel_youtube();}

    void accept_playlist(LocalPlaylistJobs::Result result)
    {
        if(load_&&load_->valid&&result.route==playlist_route()&&result.token==load_->token&&!load_->result)
            load_->result.emplace(std::move(result));
    }

    void cancel_playlist() noexcept
    {
        if(!load_)return;
        if(!load_->result)(void)playlists_->cancel(load_->token,playlist_route());
        load_.reset();
    }

    void accept_youtube(YoutubeResolverJobs::Result result){
        const auto now=Time::clock::now();
        if(youtube_load_&&result.route==playlist_route()&&result.token==youtube_load_->token&&!youtube_load_->result){
            if(now>=youtube_load_->deadline)return;
            youtube_load_->deadline=now+std::chrono::seconds{15};
            if(seek_&&seek_->valid&&seek_->ticket==youtube_load_->ticket&&seek_->session==youtube_load_->session&&now<seek_->deadline)
                seek_->deadline=youtube_load_->deadline;
            youtube_load_->result.emplace(std::move(result));
        }else if(youtube_search_&&result.route==playlist_route()&&result.token==youtube_search_->token&&!youtube_search_->result){
            if(now>=youtube_search_->deadline)return;
            youtube_search_->deadline=now+std::chrono::seconds{8};
            youtube_search_->result.emplace(std::move(result));
        }
    }
    void cancel_youtube() noexcept {
        cancel_youtube_load();cancel_youtube_search();
    }
    void cancel_youtube_load() noexcept {
        if(!youtube_load_)return;
        if(!youtube_load_->result)(void)youtube_->cancel(youtube_load_->token,playlist_route());
        youtube_load_.reset();
    }
    void cancel_youtube_search() noexcept {
        if(!youtube_search_)return;
        if(!youtube_search_->result)(void)youtube_->cancel(youtube_search_->token,playlist_route());
        youtube_search_.reset();
    }

    void observe(const ConnectionPollItem& item,Type lane,std::uint16_t self,
        const CommandSessionMessage& message,std::string_view wire) noexcept
    {
        if(message.status!=SessionGateOutput::application||!item.plan.transport||
            item.plan.phase!=ReconnectPhase::connected)return;
        command_detail::skip_spaces(wire);
        const auto kind=notification_kind(wire.substr(0,wire.find(' ')));
        if(intent_||launch_||replies_[0]||!grants_.empty()||load_||youtube_load_||youtube_search_||deletion_){
            if(client_event_detail::kind(kind))invalidate_clients(wire);
            if(message.response&&message.response->kind==ResponseInput::completed&&message.response->request){
                const auto& result=*message.response;
                const auto token=result.request->token;
                if(token==intent_token&&intent_&&!accept_proof(intent_->proof,item,result,intent_token))intent_.reset();
                if(token==reply_token&&replies_[0]&&!accept_proof(replies_[0]->proof,item,result,reply_token))pop_reply();
                if(token==playlist_token&&load_&&!accept_proof(load_->proof,item,result,playlist_token))load_->valid=false;
                if(token==youtube_playlist_token&&youtube_search_&&youtube_search_->publication&&
                    !accept_proof(*youtube_search_->publication,item,result,youtube_playlist_token))cancel_youtube_search();
                if(token==advance_token&&advance_&&play_.request()&&
                    !accept_proof(*advance_,item,result,advance_token)){
                    // The grant belongs to the selected index, including on
                    // backwards navigation; never revoke a different item.
                    if(auto* grant=selected_grant())grant->valid=false;
                }
            }
        }
        if(lane!=Type::command||kind!=NotificationKind::TextMessage||intent_)return;
        try{
            if(auto request=parse_local_playback_request(wire,controller_,self)){
                std::optional<std::uint64_t> attachment;
                if((request->action==Action::pause||request->action==Action::resume||
                    request->action==Action::next||request->action==Action::previous||
                    request->action==Action::seek||request->action==Action::volume)&&play_.playing()&&!launch_){
                    if(auto* owner=bots_.playback(bot_);owner){
                        if(const auto token=owner->token())attachment=token->generation;
                    }
                }
                intent_.emplace(Intent{request->action,std::move(request->file),std::move(request->playlist),
                    {{item.handle,item.plan.epoch,item.plan.transport->attempt,request->client},
                    Time::clock::now()+std::chrono::seconds{15},{},false},attachment,request->offset_ms,
                    request->volume,request->relative_volume,std::move(request->youtube),std::move(request->query)});
            }
        }catch(...){intent_.reset();}
    }

    // Apply ordered intents and process launch results before audio can
    // stage another packet. A bad request does not fail the daemon.
    [[nodiscard]] bool service(const ConnectionPollItem& item,Time now)
    {
        auto* owner=bots_.playback(bot_);
        if(!owner||!item.plan.transport)return false;
        if(deletion_&&(now>=deletion_->deadline||!current(deletion_->session,now)))deletion_.reset();
        if(intent_){
            auto& proof=intent_->proof;
            if(!live(proof,now))intent_.reset();
            else if(proof.verified){if(!apply(now))return false;}
            else if(!request_proof(proof,item,now,intent_token))intent_.reset();
        }
        if(!service_playlist(item,now))return false;
        service_youtube_search(item,now);
        if(!service_playback(*owner,item,now))return false;
        if(!service_queue(*owner,item,now))return false;
        service_replies(item,now);
        return true;
    }
private:
    static constexpr std::uint64_t intent_token=2,reply_token=3,send_token=4,advance_token=5,playlist_token=6,youtube_playlist_token=7;
    using Action=LocalPlaybackRequest::Action;
    using Storage=LocalPlaylistJobs::Action;
    struct Session {
        ConnectionPollHandle handle;
        std::uint64_t epoch,attempt;
        std::uint16_t client;
        bool operator==(const Session&) const noexcept=default;
        [[nodiscard]] bool matches(const ConnectionPollItem& item) const noexcept
        {
            return handle==item.handle&&epoch==item.plan.epoch&&item.plan.phase==ReconnectPhase::connected&&
                item.plan.transport&&attempt==item.plan.transport->attempt;
        }
    };
    struct Proof {
        Session session;
        Time deadline;
        std::optional<std::uint32_t> code;
        bool verified;
    };
    struct Intent {
        Action action;
        std::optional<audio::LocalMediaFile> file;
        std::optional<LocalPlaybackRequest::Selection> playlist;
        Proof proof;
        std::optional<std::uint64_t> attachment{};
        std::int64_t offset_ms=0;
        std::optional<int> volume{};
        bool relative_volume=false;
        std::optional<ResourceText> youtube{};
        std::optional<ResourceText> query{};
    };
    struct Seek {
        NativePlayManager::Ticket ticket;
        Session session;
        Time deadline;
        std::int64_t offset_ms;
        bool valid=true;
    };
    struct YoutubeLoad {
        std::uint64_t token;
        NativePlayManager::Ticket ticket;
        Session session;
        Time deadline;
        std::optional<YoutubeResolverJobs::Result> result{};
    };
    struct YoutubeSearch {
        std::uint64_t token;
        Session session;
        Time deadline;
        std::optional<YoutubeResolverJobs::Result> result{};
        bool playlist=false,play_only=false;
        std::optional<Proof> publication{};
    };
    struct PlaylistLoad {
        std::uint64_t token;
        Proof proof;
        std::size_t index;
        bool replace;
        bool editing;
        bool valid=true;
        std::optional<LocalPlaylistJobs::Result> result{};
        Storage operation=Storage::read;
        std::string id{};
    };
    struct DeleteConfirmation {
        Session session;
        Time deadline;
        std::string id;
        std::uint64_t token,revision;
        bool prompted=false;
    };
    struct Launch {
        Session session;
        Time deadline;
        bool valid=true;
    };
    struct Reply {
        Proof proof;
        std::string_view text;
        std::uint64_t deletion_token=0;
        std::optional<unsigned> volume{};
        std::string owned{};
    };
    // One session grant per playlist index, retained until the queue is
    // cleared. Previous never manufactures authority for a played item.
    struct QueuedGrant {Session session;bool valid=true;};

    [[nodiscard]] QueuedGrant* selected_grant() noexcept
    {
        const auto index=queue_.index();
        if(index<0||grants_.size()!=queue_.current_list().size()||
            static_cast<std::size_t>(index)>=grants_.size())return nullptr;
        return &grants_[static_cast<std::size_t>(index)];
    }

    [[nodiscard]] bool service_playback(typename Lifecycle::Owner& owner,const ConnectionPollItem& item,Time now)
    {
        using Result=typename NativeTransportPlayback<Lifecycle>::Result;
        using State=typename Lifecycle::TransportReactor::State;
        const auto started=playback_.publish(now);
        if(started==Result::cleanup_failed)return false;
        if(started==Result::published&&play_.after_completed(play_.ticket())!=NativePlayManager::Outcome::accepted)
            return fail_playback(now);
        if(started!=Result::idle&&started!=Result::pending&&started!=Result::published){
            finish_launch(now,"Could not start playback.");
            return select_after_failure();
        }

        if(!play_.playing())return true;
        const auto token=owner.token();
        const auto result=token?bots_.reactor().outcome(*token):std::nullopt;
        if(launch_){
            const auto playout=token?bots_.reactor().playout(*token):std::nullopt;
            if(playout&&playout->accepted_packets)finish_launch(now,"Playback started.");
            else if(!result||result->state==State::completed||result->state==State::failed||
                result->state==State::idle||now>=launch_->deadline)return fail_playback(now);
        }
        if(!result||result->state==State::failed||result->state==State::idle)
            return playback_.stop(now)&&select_after_failure();
        if(result->state==State::completed&&!item.plan.transport->write_interest){
            const auto ended=playback_.end(token->generation,now);
            if(ended==Result::cleanup_failed)return false;
            if(ended!=Result::ended){clear_queue();return playback_.stop(now);}
            if(!play_.request())clear_queue();
        }
        return true;
    }

    void invalidate_clients(std::string_view wire) noexcept
    {
        std::array<ClientEventView,command_row_limit> events{};
        const auto count=parse_client_events(wire,events);
        const auto invalidated=[&](std::uint16_t client){
            return !count||std::ranges::any_of(std::span{events}.first(*count),
                [client](const auto& event){return event.client_id==client;});
        };
        if(intent_&&invalidated(intent_->proof.session.client))intent_.reset();
        if(deletion_&&invalidated(deletion_->session.client))deletion_.reset();
        if(load_&&invalidated(load_->proof.session.client)){
            load_->valid=false;
            if(!load_->result)(void)playlists_->cancel(load_->token,playlist_route());
        }
        if(launch_&&invalidated(launch_->session.client))launch_->valid=false;
        if(youtube_load_&&invalidated(youtube_load_->session.client))cancel_youtube_load();
        if(youtube_search_&&invalidated(youtube_search_->session.client))cancel_youtube_search();
        if(seek_&&invalidated(seek_->session.client))seek_->valid=false;
        for(auto& grant:grants_)if(grant.valid&&invalidated(grant.session.client))grant.valid=false;
        if(replies_[1]&&invalidated(replies_[1]->proof.session.client))replies_[1].reset();
        if(replies_[0]&&invalidated(replies_[0]->proof.session.client))pop_reply();
    }

    [[nodiscard]] bool current(const Session& session,Time now) const noexcept
    {
        const auto* owner=bots_.playback(bot_);
        if(!owner||bots_.registry().transport(bot_)!=session.handle||!owner->guard().permits(session.epoch))return false;
        const auto plan=bots_.connections().snapshot(session.handle,now);
        return plan&&!plan->recover&&!plan->report_failure&&!plan->confirm&&session.matches({session.handle,*plan});
    }

    [[nodiscard]] bool live(const Proof& proof,Time now) const noexcept
    {return now<proof.deadline&&current(proof.session,now);}

    [[nodiscard]] bool accept_proof(Proof& proof,const ConnectionPollItem& item,
        const ResponseResult& message,std::uint64_t token) const noexcept
    {
        // A late response for a cancelled subject cannot affect its replacement.
        if(!proof.code||message.request->code!=*proof.code)return true;
        proof.verified=proof.session.matches(item)&&verify_self_channel_snapshot(message,token,
            channel_,controller_,proof.session.client);
        return proof.verified;
    }

    [[nodiscard]] TrackedSendResult request(const ConnectionPollItem& item,Time now,
        std::string_view command,std::span<const CommandField> fields,std::uint64_t token)
    {
        if(!item.plan.transport||item.plan.transport->write_interest||
            item.plan.transport->normal_command||item.plan.transport->low_command)
            return {TrackedSendStatus::busy,{}};
        std::array<char,normal_outgoing_limit> scratch{};
        return bots_.connections().request(item.handle,item.plan.epoch,item.plan.transport->attempt,
            now,command,fields,token,5000,scratch);
    }

    [[nodiscard]] static std::string_view client_id(std::uint16_t client,std::span<char,5> digits) noexcept
    {
        const auto n=std::to_chars(digits.data(),digits.data()+digits.size(),client);
        return {digits.data(),static_cast<std::size_t>(n.ptr-digits.data())};
    }

    [[nodiscard]] bool request_proof(Proof& proof,const ConnectionPollItem& item,Time now,std::uint64_t token)
    {
        if(!proof.session.matches(item))return false;
        if(proof.code)return true;
        std::array<char,5> digits{};
        const std::array<CommandField,1> fields{{{"clid",client_id(proof.session.client,digits)}}};
        const auto response=request(item,now,"clientinfo",fields,token);
        if(response.status==TrackedSendStatus::staged&&response.request&&response.request->code){
            proof.code=response.request->code;
            return true;
        }
        return response.status==TrackedSendStatus::busy||response.status==TrackedSendStatus::not_ready;
    }

    void enqueue_reply(const Session& session,Time now,std::string_view text,std::uint64_t deletion_token=0,
        std::optional<unsigned> volume={}) noexcept
    {
        if(!current(session,now))return;
        for(auto& slot:replies_)if(!slot){
            slot.emplace(Reply{{session,now+std::chrono::seconds{8},{},false},text,deletion_token,volume});
            return;
        }
    }

    void enqueue_owned_reply(const Session& session,Time now,std::string text){
        if(!current(session,now))return;
        for(auto& slot:replies_)if(!slot){
            slot.emplace(Reply{{session,now+std::chrono::seconds{8},{},false},{},0,{},std::move(text)});
            return;
        }
    }

    void service_youtube_search(const ConnectionPollItem& item,Time now){
        if(!youtube_search_)return;
        auto& pending=*youtube_search_;
        if(!current(pending.session,now)){cancel_youtube_search();return;}
        if(now>=pending.deadline){
            enqueue_reply(pending.session,now,"YouTube search timed out.");cancel_youtube_search();return;
        }
        if(!pending.result)return;
        if(pending.playlist){
            if(!pending.result->ok()||!pending.result->playlist){
                enqueue_reply(pending.session,now,format_youtube_error(pending.result->error,"YouTube playlist resolution failed."));youtube_search_.reset();return;
            }
            if(!pending.publication)pending.publication=Proof{pending.session,pending.deadline,{},false};
            if(!pending.publication->verified){
                if(!request_proof(*pending.publication,item,now,youtube_playlist_token))cancel_youtube_search();
                return;
            }
            auto completed=std::move(pending);youtube_search_.reset();
            if(completed.play_only&&(play_.playing()||play_.phase()!=NativePlayManager::Phase::idle)){
                enqueue_reply(completed.session,now,"Playback is busy. Use !add or !stop.");return;
            }
            const auto entries=completed.result->playlist->items();
            if(entries.empty()){enqueue_reply(completed.session,now,"No playable YouTube playlist entries.");return;}
            std::vector<NativePlaylistItem> tracks;tracks.reserve(entries.size());
            for(const auto& entry:entries){
                if(entry.resource.audio_type!=u"youtube"||!provider_detail::video_id(entry.resource.resource_id)){
                    enqueue_reply(completed.session,now,"Invalid YouTube playlist entry.");return;
                }
                tracks.push_back({{entry.resource.resource_id,entry.resource.title,u"youtube",{}},{}});
            }
            enqueue_tracks(tracks,*completed.publication,now,"YouTube playlist queued.");return;
        }
        if(std::ranges::all_of(replies_,[](const auto& reply){return reply.has_value();}))return;
        if(pending.result->ok()&&pending.result->search)
            enqueue_owned_reply(pending.session,now,format_youtube_search_results(*pending.result->search));
        else enqueue_reply(pending.session,now,format_youtube_error(pending.result->error,"YouTube search failed."));
        youtube_search_.reset();
    }

    void pop_reply() noexcept
    {
        replies_[0]=std::move(replies_[1]);
        replies_[1].reset();
    }

    void service_replies(const ConnectionPollItem& item,Time now)
    {
        if(!replies_[0])return;
        auto& reply=*replies_[0];
        if(!reply.proof.session.matches(item)||!live(reply.proof,now)||
            (reply.deletion_token&&(!deletion_||deletion_->token!=reply.deletion_token||
                deletion_->session!=reply.proof.session||now>=deletion_->deadline))){pop_reply();return;}
        if(!reply.proof.verified){
            if(!request_proof(reply.proof,item,now,reply_token))pop_reply();
            return;
        }
        std::string prompt;
        auto text=reply.owned.empty()?reply.text:std::string_view(reply.owned);
        if(reply.deletion_token){
            prompt="Confirm permanent playlist deletion: !list delete "+deletion_->id+
                " confirm "+std::to_string(deletion_->token);
            text=prompt;
        }else if(reply.volume){
            prompt=std::string(reply.text)+std::to_string(*reply.volume)+"%.";
            text=prompt;
        }
        std::array<char,5> digits{};
        const std::array<CommandField,3> fields{{{"targetmode","1"},
            {"target",client_id(reply.proof.session.client,digits)},{"msg",text}}};
        const auto sent=request(item,now,"sendtextmessage",fields,send_token);
        if(reply.deletion_token&&sent.status==TrackedSendStatus::staged)deletion_->prompted=true;
        // Once staged, reliable delivery and response correlation belong to
        // the connection. Never issue another command to retry that reply.
        if(sent.status!=TrackedSendStatus::busy&&sent.status!=TrackedSendStatus::not_ready)pop_reply();
    }

    void finish_launch(Time now,std::string_view text) noexcept
    {
        if(launch_&&launch_->valid)enqueue_reply(launch_->session,now,text);
        launch_.reset();
    }

    [[nodiscard]] bool fail_playback(Time now,std::string_view message="Could not start playback.")
    {
        finish_launch(now,message);
        return playback_.stop(now)&&select_after_failure();
    }

    void clear_queue() noexcept
    {
        cancel_youtube_load();advance_.reset();seek_.reset();grants_.clear();queue_.clear();
    }

    [[nodiscard]] bool select_after_failure()
    {
        cancel_youtube_load();advance_.reset();seek_.reset();
        if(selected_grant()&&static_cast<std::size_t>(queue_.index())+1<grants_.size()){
            const NativeInvokerData actor{catalog::Uid{controller_}};
            if(play_.move(actor,PlaylistMove::next,false)==NativePlayManager::Outcome::accepted)return true;
        }
        clear_queue();
        return play_.phase()==NativePlayManager::Phase::idle||
            play_.stop(true)==NativePlayManager::Outcome::accepted;
    }

    [[nodiscard]] std::uint64_t playlist_route() const noexcept {return static_cast<std::uint64_t>(bot_.id)+1;}

    void begin_playlist(Intent& intent,Time now)
    {
        const auto& session=intent.proof.session;
        if(!playlists_){enqueue_reply(session,now,"Named playlists are not configured.");return;}
        const bool editing=intent.action==Action::list_edit;
        if(editing&&!playlists_->writable()){enqueue_reply(session,now,"Named playlist editing is disabled.");return;}
        auto& operation=intent.playlist->operation;
        const auto action=operation.action;
        auto id=operation.id;
        auto deadline=intent.proof.deadline;
        if(action==Storage::delete_prepare)deletion_.reset();
        if(action==Storage::erase){
            if(!deletion_||!deletion_->prompted||deletion_->session!=session||deletion_->id!=id||
                deletion_->token!=operation.confirmation||now>=deletion_->deadline){
                enqueue_reply(session,now,"No matching deletion confirmation. Request deletion again.");
                return;
            }
            operation.expected_revision=deletion_->revision;
            deadline=std::min(deadline,deletion_->deadline);
            deletion_.reset(); // A challenge authorizes at most one submitted deletion.
        }
        const auto token=playlists_->submit({playlist_route(),std::move(operation),deadline});
        if(!token){enqueue_reply(session,now,"Could not schedule the playlist request.");return;}
        load_.emplace(PlaylistLoad{*token,{session,deadline,{},false},
            intent.playlist->index,intent.action==Action::list_play,editing,true,{},action,std::move(id)});
    }

    [[nodiscard]] static std::string_view edit_reply(const LocalPlaylistJobs::Result& result) noexcept
    {
        switch(result.status){
        case NativeConfigIo::ok:return "Playlist saved.";
        case NativeConfigIo::exists:return "Playlist already exists.";
        case NativeConfigIo::missing:return "Playlist not found.";
        case NativeConfigIo::uncertain:return "Playlist save could not be confirmed. Check it before retrying.";
        default:return "Could not save the playlist.";
        }
    }

    [[nodiscard]] bool service_playlist(const ConnectionPollItem& item,Time now)
    {
        if(!load_)return true;
        if(!load_->valid||!current(load_->proof.session,now)){cancel_playlist();return true;}
        if(load_->editing&&load_->result){
            const auto& result=*load_->result;
            if(!result.cancelled){
                if(load_->operation==Storage::delete_prepare&&result.ok()&&result.revision&&now<load_->proof.deadline){
                    deletion_.emplace(DeleteConfirmation{load_->proof.session,now+std::chrono::seconds{30},
                        std::move(load_->id),result.token,*result.revision});
                    enqueue_reply(deletion_->session,now,{},deletion_->token);
                }else if(load_->operation==Storage::erase){
                    enqueue_reply(load_->proof.session,now,result.ok()?"Playlist deleted.":
                        result.status==NativeConfigIo::uncertain?"Playlist deletion could not be confirmed. Check it before retrying.":
                        "Could not delete the playlist. Request deletion again.");
                }else if(load_->operation==Storage::delete_prepare){
                    enqueue_reply(load_->proof.session,now,result.status==NativeConfigIo::missing?
                        "Playlist not found.":"Could not prepare playlist deletion.");
                }else enqueue_reply(load_->proof.session,now,edit_reply(result));
            }
            load_.reset();return true;
        }
        if(now>=load_->proof.deadline){
            // A write that claimed publication must report the storage
            // result even when the final directory sync crosses the deadline.
            if(!load_->editing)cancel_playlist();
            else if(playlists_->cancel(load_->token,playlist_route()))load_.reset();
            return true;
        }
        if(!load_->result)return true;
        if(intent_&&intent_->action==Action::stop)return true;
        if(!load_->result->ok()||!load_->result->playlist){
            enqueue_reply(load_->proof.session,now,"Could not load a local playlist.");
            load_.reset();return true;
        }
        if(!load_->proof.verified){
            if(!request_proof(load_->proof,item,now,playlist_token))cancel_playlist();
            return true;
        }
        auto loaded=std::move(*load_);load_.reset();
        const auto items=loaded.result->playlist->items();
        if(loaded.index>=items.size()){
            enqueue_reply(loaded.proof.session,now,"Playlist start index is out of range.");
            return true;
        }
        if(loaded.replace){
            if(!playback_.stop(now))return false;
            finish_launch(now,"Playback cancelled.");
            clear_queue();
        }
        enqueue_tracks(items.subspan(loaded.index),loaded.proof,now,"Playlist queued.");
        return true;
    }

    void control_pause(const Intent& intent,Time now)
    {
        using State=typename Lifecycle::TransportReactor::State;
        const auto& session=intent.proof.session;
        auto* owner=bots_.playback(bot_);
        const auto token=owner?owner->token():std::nullopt;
        if(!intent.attachment||!token||token->generation!=*intent.attachment||
            !play_.playing()||play_.phase()!=NativePlayManager::Phase::idle||launch_){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return;
        }
        auto& reactor=bots_.reactor();
        const auto outcome=reactor.outcome(*token);
        if(!outcome||(outcome->state!=State::active&&outcome->state!=State::blocked&&outcome->state!=State::paused)){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return;
        }
        // Match the managed pause toggle. Resume and argument-free play
        // are idempotent and do not start an unadmitted replacement track.
        if(outcome->state==State::paused){
            enqueue_reply(session,now,reactor.resume(*token)?"Playback resumed.":"Could not resume playback.");
        }else if(intent.action==Action::resume){
            enqueue_reply(session,now,"Playback is already running.");
        }else{
            // The reactor retains any not-yet-staged packet. A datagram
            // already owned by the transport may finish sending.
            enqueue_reply(session,now,reactor.pause(*token)?"Playback paused.":"Could not pause playback.");
        }
    }

    void control_volume(const Intent& intent,Time now)
    {
        using State=typename Lifecycle::TransportReactor::State;
        const auto& session=intent.proof.session;
        auto* owner=bots_.playback(bot_);
        const auto token=owner?owner->token():std::nullopt;
        if(!intent.attachment||!token||token->generation!=*intent.attachment||
            !play_.playing()||play_.phase()!=NativePlayManager::Phase::idle||launch_){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return;
        }
        const auto outcome=bots_.reactor().outcome(*token);
        const auto current_level=owner->human_volume(*token);
        if(!current_level||!outcome||(outcome->state!=State::active&&outcome->state!=State::blocked&&outcome->state!=State::paused)){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return;
        }
        if(!intent.volume){enqueue_reply(session,now,"Current volume: ",0,*current_level);return;}
        const auto next=intent.relative_volume?static_cast<int>(*current_level)+*intent.volume:*intent.volume;
        if(next<0||next>100){enqueue_reply(session,now,"Volume must be between 0 and 100.");return;}
        if(next!=static_cast<int>(*current_level)&&!owner->set_human_volume(*token,static_cast<unsigned>(next))){
            enqueue_reply(session,now,"Could not change volume.");return;
        }
        enqueue_reply(session,now,"Volume set to ",0,static_cast<unsigned>(next));
    }

    [[nodiscard]] bool navigate(const Intent& intent,Time now)
    {
        using State=typename Lifecycle::TransportReactor::State;
        const auto& session=intent.proof.session;
        auto* owner=bots_.playback(bot_);
        const auto token=owner?owner->token():std::nullopt;
        if(!intent.attachment||!token||token->generation!=*intent.attachment||
            !play_.playing()||play_.phase()!=NativePlayManager::Phase::idle||launch_||!selected_grant()){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return true;
        }
        const auto outcome=bots_.reactor().outcome(*token);
        if(!outcome||(outcome->state!=State::active&&outcome->state!=State::blocked&&outcome->state!=State::paused)){
            enqueue_reply(session,now,"No confirmed track is available for playback control.");
            return true;
        }
        const bool seeking=intent.action==Action::seek;
        const bool forward=intent.action==Action::next;
        const auto index=static_cast<std::size_t>(queue_.index());
        if(seeking&&queue_.current_list().at(index).resource.audio_type==u"youtube"){
            const auto& song=play_.current()->play_resource.song_info;
            if(song&&song->length&&song->length->count()>0&&ResourceTicks{intent.offset_ms*10'000}>=*song->length){
                enqueue_reply(session,now,"Seek position is outside this track.");return true;
            }
        }
        if(seeking&&outcome->state==State::paused){
            enqueue_reply(session,now,"Resume playback before seeking.");
            return true;
        }
        if(!seeking&&((forward&&index+1>=grants_.size())||(!forward&&index==0))){
            enqueue_reply(session,now,forward?"No next track.":"No previous track.");
            return true;
        }
        const auto target=seeking?index:forward?index+1:index-1;
        const auto& grant=grants_[target];
        if(!grant.valid||!current(grant.session,now)||(seeking&&grant.session!=session)){
            enqueue_reply(session,now,"The selected track is no longer authorized.");
            return true;
        }
        // Stop clears the manager attachment, not the queue. The shared
        // cleanup worker owns the old decoder and the binding discards
        // its staged voice. service_queue waits for cleanup and a fresh
        // proof of the original target grant before starting a new file.
        advance_.reset();seek_.reset();
        if(!playback_.stop(now))return false;
        const NativeInvokerData actor{catalog::Uid{controller_}};
        if(play_.jump(actor,static_cast<std::int32_t>(target))!=NativePlayManager::Outcome::accepted){
            clear_queue();
            enqueue_reply(session,now,"Could not select the track.");
            return play_.stop(true)==NativePlayManager::Outcome::accepted;
        }
        if(seeking)seek_=Seek{play_.ticket(),session,intent.proof.deadline,intent.offset_ms};
        return true;
    }

    [[nodiscard]] bool apply(Time now)
    {
        auto intent=std::move(*intent_);intent_.reset();
        const auto& session=intent.proof.session;
        if(intent.action==Action::stop){
            const bool loading=load_&&!load_->editing;
            const bool loading_youtube=youtube_search_&&youtube_search_->playlist;
            const bool playing=play_.playing()||launch_||!grants_.empty()||loading||loading_youtube||youtube_load_.has_value();
            if(loading)cancel_playlist();
            if(loading_youtube)cancel_youtube_search();
            cancel_youtube_load();
            if(!playback_.stop(now))return false;
            finish_launch(now,"Playback cancelled.");
            clear_queue();
            enqueue_reply(session,now,playing?"Playback stopped.":"No playback is active.");
            return true;
        }
        if(intent.action==Action::pause||intent.action==Action::resume){control_pause(intent,now);return true;}
        if(intent.action==Action::invalid_volume){enqueue_reply(session,now,"Choose a whole volume level or +/- change from 0 to 100.");return true;}
        if(intent.action==Action::volume){control_volume(intent,now);return true;}
        if(intent.action==Action::invalid_search){enqueue_reply(session,now,"Use !search from youtube QUERY.");return true;}
        if(intent.action==Action::youtube_search||intent.action==Action::youtube_playlist_play||intent.action==Action::youtube_playlist_add){
            const bool playlist=intent.action!=Action::youtube_search;
            const bool play_only=intent.action==Action::youtube_playlist_play;
            if(!youtube_||!youtube_admit_||!intent.query){enqueue_reply(session,now,"YouTube search is not configured.");return true;}
            if(youtube_search_){enqueue_reply(session,now,"A YouTube discovery request is already pending.");return true;}
            if(play_only&&(play_.playing()||play_.phase()!=NativePlayManager::Phase::idle)){
                enqueue_reply(session,now,"Playback is busy. Use !add or !stop.");return true;
            }
            YoutubeResolverJobs::Request job;job.route=playlist_route();
            job.kind=playlist?YoutubeResolverJobs::Kind::playlist:YoutubeResolverJobs::Kind::search;
            job.type=u"youtube";job.link=std::move(*intent.query);job.admit=youtube_admit_;job.deadline=now+std::chrono::seconds{20};
            const auto deadline=job.deadline;auto token=youtube_->submit(std::move(job));
            if(!token){enqueue_reply(session,now,"YouTube resolver is busy or unavailable.");return true;}
            youtube_search_=YoutubeSearch{*token,session,deadline,{},playlist,play_only,{}};return true;
        }
        if(load_){enqueue_reply(session,now,"A playlist request is pending.");return true;}
        if(youtube_search_&&youtube_search_->playlist&&(intent.action==Action::play||intent.action==Action::add||intent.playlist)){
            enqueue_reply(session,now,"A YouTube playlist request is pending.");return true;
        }
        if(intent.action==Action::invalid_seek){
            enqueue_reply(session,now,"Choose a seek position from 0 to 600 whole seconds.");return true;
        }
        if(intent.action==Action::next||intent.action==Action::previous||intent.action==Action::seek)
            return navigate(intent,now);
        if(intent.action==Action::invalid_list){
            enqueue_reply(session,now,"Invalid playlist name, file, title or index.");
            return true;
        }
        if(intent.playlist){begin_playlist(intent,now);return true;}
        if(intent.action==Action::invalid_file){
            enqueue_reply(session,now,"Choose a relative WAV, MP3, FLAC or Ogg file.");
            return true;
        }
        const bool idle=!play_.playing()&&play_.phase()==NativePlayManager::Phase::idle;
        if(intent.action==Action::play&&!idle){
            enqueue_reply(session,now,"Playback is busy. Use !add or !stop.");
            return true;
        }
        if(intent.youtube){
            if(!youtube_||!youtube_admit_){enqueue_reply(session,now,"YouTube playback is not configured.");return true;}
            NativePlaylistItem track{{*intent.youtube,{},u"youtube",{}},{}};
            enqueue_tracks(std::span(&track,1),intent.proof,now,"Queued for playback.");return true;
        }
        if(!intent.file)return true;
        auto name=native_utf8_to_utf16(intent.file->path());
        if(!name)return true;
        NativePlaylistItem item{{*name,*name,u"local",{}},{}};
        enqueue_tracks(std::span(&item,1),intent.proof,now,"Queued for playback.");
        return true;
    }

    void enqueue_tracks(std::span<const NativePlaylistItem> items,const Proof& proof,Time now,std::string_view queued_message)
    {
        const auto& session=proof.session;
        if(items.empty()||items.size()>NativePlaylist::max_songs-queue_.current_list().size()){
            enqueue_reply(session,now,"The playback queue is full.");return;
        }
        const bool idle=!play_.playing()&&play_.phase()==NativePlayManager::Phase::idle;
        const auto previous=grants_.size();
        grants_.insert(grants_.end(),items.size(),QueuedGrant{session,true});
        const NativeInvokerData actor{catalog::Uid{controller_}};
        const auto result=play_.enqueue(actor,items);
        if(result!=NativePlayManager::Outcome::accepted){
            grants_.resize(previous);
            if(idle)clear_queue();
            enqueue_reply(session,now,result==NativePlayManager::Outcome::full?
                "The playback queue is full.":"Could not queue playback.");
            return;
        }
        if(idle)advance_=proof;
        else enqueue_reply(session,now,queued_message);
    }

    [[nodiscard]] bool service_queue(typename Lifecycle::Owner& owner,const ConnectionPollItem& item,Time now)
    {
        const auto* request=play_.request();
        if(youtube_load_&&(!request||request->ticket!=youtube_load_->ticket||
            !current(youtube_load_->session,now)||now>=youtube_load_->deadline)){
            const bool was_current=request&&request->ticket==youtube_load_->ticket;
            if(was_current&&now>=youtube_load_->deadline)enqueue_reply(youtube_load_->session,now,"YouTube resolution timed out.");
            cancel_youtube_load();
            if(was_current)return select_after_failure();
        }
        if(!request||!owner.media_can_start(now)||(intent_&&intent_->action==Action::stop))return true;
        auto* grant=selected_grant();
        if(!grant){clear_queue();return playback_.stop(now);}
        if(youtube_load_){
            if(!grant->valid||grant->session!=youtube_load_->session){
                cancel_youtube_load();return select_after_failure();
            }
            if(!youtube_load_->result)return true;
            // A resolved media descriptor may be held briefly while a fresh
            // private client/channel proof is obtained before publication.
        }
        if(seek_&&(!seek_->valid||seek_->ticket!=request->ticket||
            seek_->session!=grant->session||now>=seek_->deadline||!current(seek_->session,now))){
            enqueue_reply(seek_->session,now,"Seek cancelled.");
            return select_after_failure();
        }
        if(!advance_)advance_=Proof{grant->session,seek_?seek_->deadline:now+std::chrono::seconds{15},{},false};
        if(!grant->valid||advance_->session!=grant->session||!live(*advance_,now)||
            (!advance_->verified&&!request_proof(*advance_,item,now,advance_token))){
            grant->valid=false;
            return select_after_failure();
        }
        if(!advance_->verified)return true;

        const auto deadline=advance_->deadline;
        const auto session=grant->session;
        const auto ticket=request->ticket;
        if(request->item.resource.audio_type==u"youtube"){
            if(!youtube_||!youtube_admit_){
                enqueue_reply(session,now,"YouTube playback is unavailable.");return select_after_failure();
            }
            if(!youtube_load_){
                YoutubeResolverJobs::Request job;
                job.route=playlist_route();job.kind=YoutubeResolverJobs::Kind::by_id;job.resource=request->item.resource;
                job.admit=youtube_admit_;job.deadline=now+std::chrono::seconds{35};job.prepare_audio=true;
                const auto until=job.deadline;auto token=youtube_->submit(std::move(job));
                advance_.reset();
                if(!token){enqueue_reply(session,now,"YouTube resolver is busy or unavailable.");return select_after_failure();}
                if(seek_)seek_->deadline=until;
                youtube_load_=YoutubeLoad{*token,ticket,session,until};return true;
            }
            auto result=std::move(*youtube_load_->result);youtube_load_.reset();advance_.reset();
            const auto offset_ms=seek_?seek_->offset_ms:0;
            if(seek_&&result.play){
                const auto& song=result.play->song_info;
                if(song&&song->length&&song->length->count()>0&&ResourceTicks{offset_ms*10'000}>=*song->length){
                    seek_.reset();launch_=Launch{session,deadline,true};return fail_playback(now,"Seek position is outside this track.");
                }
                if(!result.play->play_info)result.play->play_info.emplace();
                result.play->play_info->start_offset=ResourceTicks{offset_ms*10'000};
            }
            seek_.reset();
            launch_=Launch{session,deadline,true};
            if(!result.ok()||!result.play||!result.audio||!result.audio->input||
                result.play->resource!=request->item.resource||
                play_.resolved(ticket,*result.play)!=NativePlayManager::Outcome::accepted)
                return fail_playback(now,format_youtube_error(result.error,"Could not start playback."));
            using Result=typename NativeTransportPlayback<Lifecycle>::Result;
            const auto started=playback_.begin(ticket,now,deadline,std::move(result.audio->input),result.audio->format,[this,session]{
                return launch_&&launch_->valid&&launch_->session==session&&current(session,Time::clock::now());
            },offset_ms);
            if(started==Result::pending)return true;
            return started!=Result::cleanup_failed&&fail_playback(now);
        }
        auto path=native_utf16_to_utf8(request->item.resource.resource_id);
        auto input=path?audio::LocalMediaFile::parse(*path):std::nullopt;
        NativePlayResource file{};
        file.resource=request->item.resource;file.play_uri=file.resource.resource_id;
        const auto offset_ms=seek_?seek_->offset_ms:0;
        if(seek_){file.play_info.emplace();file.play_info->start_offset=ResourceTicks{offset_ms*10'000};}
        advance_.reset();seek_.reset();
        launch_=Launch{session,deadline,true};
        if(!input||play_.resolved(ticket,file)!=NativePlayManager::Outcome::accepted)return fail_playback(now);
        using Result=typename NativeTransportPlayback<Lifecycle>::Result;
        const auto result=playback_.begin_local(ticket,now,deadline,
            {root_,std::move(*input),offset_ms},[this,session]{
                return launch_&&launch_->valid&&launch_->session==session&&current(session,Time::clock::now());
            });
        if(result==Result::pending)return true;
        return result!=Result::cleanup_failed&&fail_playback(now);
    }

    Lifecycle& bots_;
    BotRegistration bot_;
    const std::string controller_;
    const std::uint64_t channel_;
    std::shared_ptr<const audio::LocalMediaRoot> root_;
    NativePlaylistManager queue_;
    NativePlayManager play_{queue_};
    NativeTransportPlayback<Lifecycle> playback_;
    LocalPlaylistJobs* const playlists_;
    YoutubeResolverJobs* const youtube_;
    const std::function<bool(std::u16string_view)> youtube_admit_;
    std::optional<Intent> intent_;
    std::optional<PlaylistLoad> load_;
    std::optional<YoutubeLoad> youtube_load_;
    std::optional<YoutubeSearch> youtube_search_;
    std::optional<DeleteConfirmation> deletion_;
    std::optional<Launch> launch_;
    std::deque<QueuedGrant> grants_;
    std::optional<Proof> advance_;
    std::optional<Seek> seek_;
    std::array<std::optional<Reply>,2> replies_{};
};
}
