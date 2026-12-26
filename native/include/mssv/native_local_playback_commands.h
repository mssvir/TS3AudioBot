// Licensed under OSL-3.0. Opt-in playback commands for one pinned TS bot.
#pragma once
#include "mssv/native_transport_playback.h"
#include "mssv/ts_text_message.h"
#include <deque>

namespace mssv::ts {
struct LocalPlaybackRequest {
    enum class Action {play,add,stop,invalid_file};
    std::uint16_t client;
    Action action;
    std::optional<audio::LocalMediaFile> file;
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
    std::array<char,play.size()+audio::LocalMediaFile::max_path> command{};
    const auto size=unescape_command_value(text->message,command);
    if(!size)return {};
    const std::string_view value(command.data(),*size);
    using Action=LocalPlaybackRequest::Action;
    if(value=="!stop")return LocalPlaybackRequest{text->invoker_id,Action::stop,{}};
    if(value=="!play"||value=="!add")return LocalPlaybackRequest{text->invoker_id,Action::invalid_file,{}};
    constexpr std::string_view add="!add ";
    const auto prefix=value.starts_with(play)?play:value.starts_with(add)?add:std::string_view{};
    if(prefix.empty())return {};
    auto file=audio::LocalMediaFile::parse(value.substr(prefix.size()));
    const auto action=prefix==play?Action::play:Action::add;
    return LocalPlaybackRequest{text->invoker_id,file?action:Action::invalid_file,std::move(file)};
}

template<class Lifecycle>
class NativeLocalPlaybackCommands {
public:
    using Time=typename Lifecycle::Time;
    NativeLocalPlaybackCommands(Lifecycle& bots,BotRegistration bot,std::string controller,std::uint64_t channel,
        std::shared_ptr<const audio::LocalMediaRoot> root,std::string executable)
        :bots_(bots),bot_(bot),controller_(std::move(controller)),channel_(channel),root_(std::move(root)),
         playback_(bots,bot,play_,std::move(executable)){}
    NativeLocalPlaybackCommands(const NativeLocalPlaybackCommands&)=delete;
    NativeLocalPlaybackCommands& operator=(const NativeLocalPlaybackCommands&)=delete;

    void observe(const ConnectionPollItem& item,Type lane,std::uint16_t self,
        const CommandSessionMessage& message,std::string_view wire) noexcept
    {
        if(message.status!=SessionGateOutput::application||!item.plan.transport||
            item.plan.phase!=ReconnectPhase::connected)return;
        command_detail::skip_spaces(wire);
        const auto kind=notification_kind(wire.substr(0,wire.find(' ')));
        if(intent_||launch_||replies_[0]||!queued_.empty()){
            if(client_event_detail::kind(kind))invalidate_clients(wire);
            if(message.response&&message.response->kind==ResponseInput::completed&&message.response->request){
                const auto& result=*message.response;
                const auto token=result.request->token;
                if(token==intent_token&&intent_&&!accept_proof(intent_->proof,item,result,intent_token))intent_.reset();
                if(token==reply_token&&replies_[0]&&!accept_proof(replies_[0]->proof,item,result,reply_token))pop_reply();
                if(token==advance_token&&advance_&&!queued_.empty()&&!accept_proof(*advance_,item,result,advance_token)){
                    // Keep the selected playlist item until owner-side service
                    // can account for the denial and move its cursor.
                    queued_.front().valid=false;
                }
            }
        }
        if(lane!=Type::command||kind!=NotificationKind::TextMessage||intent_)return;
        try{
            if(auto request=parse_local_playback_request(wire,controller_,self))
                intent_.emplace(Intent{request->action,std::move(request->file),
                    {{item.handle,item.plan.epoch,item.plan.transport->attempt,request->client},
                    Time::clock::now()+std::chrono::seconds{15},{},false}});
        }catch(...){intent_.reset();}
    }

    // Apply ordered intents and process launch results before audio can
    // stage another packet. A bad request does not fail the daemon.
    [[nodiscard]] bool service(const ConnectionPollItem& item,Time now)
    {
        auto* owner=bots_.playback(bot_);
        if(!owner||!item.plan.transport)return false;
        if(intent_){
            auto& proof=intent_->proof;
            if(!live(proof,now))intent_.reset();
            else if(proof.verified){if(!apply(now))return false;}
            else if(!request_proof(proof,item,now,intent_token))intent_.reset();
        }
        if(!service_playback(*owner,item,now))return false;
        if(!service_queue(*owner,item,now))return false;
        service_replies(item,now);
        return true;
    }
private:
    static constexpr std::uint64_t intent_token=2,reply_token=3,send_token=4,advance_token=5;
    using Action=LocalPlaybackRequest::Action;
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
        Proof proof;
    };
    struct Launch {
        Session session;
        Time deadline;
        bool valid=true;
    };
    struct Reply {
        Proof proof;
        std::string_view text;
    };
    // The NativePlayManager owns playlist items and cursor. This FIFO is
    // only the matching session grant for each item not yet launched.
    struct QueuedGrant {Session session;bool valid=true;};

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
        if(launch_&&invalidated(launch_->session.client))launch_->valid=false;
        for(auto& grant:queued_)if(grant.valid&&invalidated(grant.session.client))grant.valid=false;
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

    void enqueue_reply(const Session& session,Time now,std::string_view text) noexcept
    {
        if(!current(session,now))return;
        for(auto& slot:replies_)if(!slot){
            slot.emplace(Reply{{session,now+std::chrono::seconds{8},{},false},text});
            return;
        }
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
        if(!reply.proof.session.matches(item)||!live(reply.proof,now)){pop_reply();return;}
        if(!reply.proof.verified){
            if(!request_proof(reply.proof,item,now,reply_token))pop_reply();
            return;
        }
        std::array<char,5> digits{};
        const std::array<CommandField,3> fields{{{"targetmode","1"},
            {"target",client_id(reply.proof.session.client,digits)},{"msg",reply.text}}};
        const auto sent=request(item,now,"sendtextmessage",fields,send_token);
        // Once staged, reliable delivery and response correlation belong to
        // the connection. Never issue another command to retry that reply.
        if(sent.status!=TrackedSendStatus::busy&&sent.status!=TrackedSendStatus::not_ready)pop_reply();
    }

    void finish_launch(Time now,std::string_view text) noexcept
    {
        if(launch_&&launch_->valid)enqueue_reply(launch_->session,now,text);
        launch_.reset();
    }

    [[nodiscard]] bool fail_playback(Time now)
    {
        finish_launch(now,"Could not start playback.");
        return playback_.stop(now)&&select_after_failure();
    }

    void clear_queue() noexcept
    {
        advance_.reset();queued_.clear();queue_.clear();
    }

    [[nodiscard]] bool select_after_failure()
    {
        advance_.reset();
        if(!queued_.empty()){
            const NativeInvokerData actor{catalog::Uid{controller_}};
            if(play_.move(actor,PlaylistMove::next,false)==NativePlayManager::Outcome::accepted)return true;
        }
        clear_queue();
        return play_.phase()==NativePlayManager::Phase::idle||
            play_.stop(true)==NativePlayManager::Outcome::accepted;
    }

    [[nodiscard]] bool apply(Time now)
    {
        auto intent=std::move(*intent_);intent_.reset();
        const auto& session=intent.proof.session;
        if(intent.action==Action::stop){
            const bool playing=play_.playing()||launch_||!queued_.empty();
            if(!playback_.stop(now))return false;
            finish_launch(now,"Playback cancelled.");
            clear_queue();
            enqueue_reply(session,now,playing?"Playback stopped.":"No playback is active.");
            return true;
        }
        if(intent.action==Action::invalid_file){
            enqueue_reply(session,now,"Choose a relative WAV, MP3, FLAC or Ogg file.");
            return true;
        }
        const bool idle=!play_.playing()&&play_.phase()==NativePlayManager::Phase::idle;
        if(intent.action==Action::play&&!idle){
            enqueue_reply(session,now,"Playback is busy. Use !add or !stop.");
            return true;
        }
        auto name=native_utf8_to_utf16(intent.file->path());
        if(!name)return true;
        NativeInvokerData actor{catalog::Uid{controller_}};
        NativePlaylistItem item{{*name,*name,u"local",{}},{}};
        queued_.push_back({session,true});
        const auto result=play_.enqueue(actor,std::span(&item,1));
        if(result!=NativePlayManager::Outcome::accepted){
            queued_.pop_back();
            if(idle)clear_queue();
            enqueue_reply(session,now,result==NativePlayManager::Outcome::full?
                "The playback queue is full.":"Could not queue playback.");
            return true;
        }
        if(idle)advance_=intent.proof;
        else enqueue_reply(session,now,"Queued for playback.");
        return true;
    }

    [[nodiscard]] bool service_queue(typename Lifecycle::Owner& owner,const ConnectionPollItem& item,Time now)
    {
        const auto* request=play_.request();
        if(!request||!owner.media_can_start(now)||(intent_&&intent_->action==Action::stop))return true;
        if(queued_.empty()){clear_queue();return playback_.stop(now);}
        const auto grant=queued_.front();
        if(!advance_)advance_=Proof{grant.session,now+std::chrono::seconds{15},{},false};
        if(!grant.valid||!live(*advance_,now)||(!advance_->verified&&!request_proof(*advance_,item,now,advance_token))){
            queued_.pop_front();
            return select_after_failure();
        }
        if(!advance_->verified)return true;

        const auto deadline=advance_->deadline;
        const auto session=grant.session;
        const auto ticket=request->ticket;
        auto path=native_utf16_to_utf8(request->item.resource.resource_id);
        auto input=path?audio::LocalMediaFile::parse(*path):std::nullopt;
        NativePlayResource file{};
        file.resource=request->item.resource;file.play_uri=file.resource.resource_id;
        queued_.pop_front();advance_.reset();
        launch_=Launch{session,deadline,true};
        if(!input||play_.resolved(ticket,file)!=NativePlayManager::Outcome::accepted)return fail_playback(now);
        using Result=typename NativeTransportPlayback<Lifecycle>::Result;
        const auto result=playback_.begin_local(ticket,now,deadline,
            {root_,std::move(*input)},[this,session]{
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
    std::optional<Intent> intent_;
    std::optional<Launch> launch_;
    std::deque<QueuedGrant> queued_;
    std::optional<Proof> advance_;
    std::array<std::optional<Reply>,2> replies_{};
};
}
