// Licensed under OSL-3.0. Opt-in playback commands for one pinned TS bot.
#pragma once
#include "mssv/native_transport_playback.h"
#include "mssv/ts_text_message.h"

namespace mssv::ts {
struct LocalPlaybackRequest {
    std::uint16_t client;
    std::optional<audio::LocalMediaFile> file; // absent for !stop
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
    if(value=="!stop")return LocalPlaybackRequest{text->invoker_id,{}};
    if(!value.starts_with(play))return {};
    auto file=audio::LocalMediaFile::parse(value.substr(play.size()));
    if(!file)return {};
    return LocalPlaybackRequest{text->invoker_id,std::move(file)};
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
        if(!item.plan.transport||item.plan.phase!=ReconnectPhase::connected)return;
        command_detail::skip_spaces(wire);
        const auto kind=notification_kind(wire.substr(0,wire.find(' ')));
        if(intent_||approval_){
            if(client_event_detail::kind(kind))invalidate_clients(wire);
            if(intent_&&message.response&&message.response->kind==ResponseInput::completed&&
                message.response->request&&message.response->request->token==request_token){
                if(!intent_->code||message.response->request->code!=*intent_->code)return;
                const auto& subject=intent_->session;
                if(subject.matches(item)&&verify_self_channel_snapshot(*message.response,request_token,
                    channel_,controller_,subject.client))intent_->verified=true;
                else intent_.reset();
                return;
            }
        }
        if(lane!=Type::command||kind!=NotificationKind::TextMessage||intent_)return;
        try{
            if(auto request=parse_local_playback_request(wire,controller_,self))
                intent_.emplace(Intent{std::move(request->file),
                    {item.handle,item.plan.epoch,item.plan.transport->attempt,request->client},
                    Time::clock::now()+std::chrono::seconds{15},{},false});
        }catch(...){intent_.reset();}
    }

    // Apply ordered intents and process launch results before audio can
    // stage another packet. A bad request does not fail the daemon.
    [[nodiscard]] bool service(const ConnectionPollItem& item,Time now)
    {
        using Result=typename NativeTransportPlayback<Lifecycle>::Result;
        using State=typename Lifecycle::TransportReactor::State;
        auto* owner=bots_.playback(bot_);
        if(!owner||!item.plan.transport)return false;
        if(intent_){
            if(now>=intent_->deadline||!current(intent_->session,now))intent_.reset();
            else if(!intent_->verified)verify(item,now);
            else if(!apply(*owner,now))return false;
        }
        const auto started=playback_.publish(now);
        if(started==Result::cleanup_failed)return false;
        if(started!=Result::pending)approval_.reset();
        if(started==Result::published&&play_.after_completed(play_.ticket())!=NativePlayManager::Outcome::accepted)
            return playback_.stop(now);

        if(!play_.playing())return true;
        const auto token=owner->token();
        const auto result=token?bots_.reactor().outcome(*token):std::nullopt;
        if(!result||result->state==State::failed||result->state==State::idle||
            (result->state==State::completed&&!item.plan.transport->write_interest))return playback_.stop(now);
        return true;
    }
private:
    static constexpr std::uint64_t request_token=2;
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
    struct Intent {
        std::optional<audio::LocalMediaFile> file;
        Session session;
        Time deadline;
        std::optional<std::uint32_t> code;
        bool verified;
    };

    void invalidate_clients(std::string_view wire) noexcept
    {
        std::array<ClientEventView,command_row_limit> events{};
        const auto count=parse_client_events(wire,events);
        const auto invalidated=[&](std::uint16_t client){
            return !count||std::ranges::any_of(std::span{events}.first(*count),
                [client](const auto& event){return event.client_id==client;});
        };
        if(intent_&&invalidated(intent_->session.client))intent_.reset();
        if(approval_&&invalidated(approval_->client))approval_.reset();
    }

    [[nodiscard]] bool current(const Session& session,Time now) const noexcept
    {
        const auto* owner=bots_.playback(bot_);
        if(!owner||bots_.registry().transport(bot_)!=session.handle||!owner->guard().permits(session.epoch))return false;
        const auto plan=bots_.connections().snapshot(session.handle,now);
        return plan&&!plan->recover&&!plan->report_failure&&!plan->confirm&&session.matches({session.handle,*plan});
    }

    void verify(const ConnectionPollItem& item,Time now)
    {
        if(intent_->code||!item.plan.transport||item.plan.transport->write_interest||
            item.plan.transport->normal_command||item.plan.transport->low_command)return;
        std::array<char,5> digits{};
        const auto n=std::to_chars(digits.data(),digits.data()+digits.size(),intent_->session.client);
        if(n.ec!=std::errc{}){intent_.reset();return;}
        const std::array<CommandField,1> fields{{{"clid",{digits.data(),static_cast<std::size_t>(n.ptr-digits.data())}}}};
        std::array<char,normal_outgoing_limit> scratch{};
        const auto response=bots_.connections().request(item.handle,item.plan.epoch,item.plan.transport->attempt,
            now,"clientinfo",fields,request_token,5000,scratch);
        if(response.status==TrackedSendStatus::staged&&response.request&&response.request->code)
            intent_->code=response.request->code;
        else if(response.status!=TrackedSendStatus::busy&&response.status!=TrackedSendStatus::not_ready)intent_.reset();
    }

    [[nodiscard]] bool apply(typename Lifecycle::Owner& owner,Time now)
    {
        if(!intent_->file){intent_.reset();approval_.reset();return playback_.stop(now);}
        if(play_.playing()||play_.phase()!=NativePlayManager::Phase::idle){intent_.reset();return true;}
        if(!owner.media_can_start(now))return true;
        auto intent=std::move(*intent_);intent_.reset();
        auto name=native_utf8_to_utf16(intent.file->path());
        if(!name)return true;
        NativeInvokerData actor{catalog::Uid{controller_}};
        NativePlaylistItem item{{*name,*name,u"local",{}},{}};
        NativePlayResource file{};file.resource=item.resource;file.play_uri=std::move(*name);
        using Outcome=NativePlayManager::Outcome;
        if(play_.play_items(actor,std::span(&item,1))!=Outcome::accepted)return true;
        if(play_.resolved(play_.ticket(),file)!=Outcome::accepted)return playback_.stop(now);
        approval_=intent.session;
        using Result=typename NativeTransportPlayback<Lifecycle>::Result;
        const auto result=playback_.begin_local(play_.ticket(),now,intent.deadline,
            {root_,std::move(*intent.file)},[this,session=intent.session]{
                return approval_==session&&current(session,Time::clock::now());
            });
        if(result==Result::pending)return true;
        approval_.reset();
        return result!=Result::cleanup_failed&&playback_.stop(now);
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
    std::optional<Session> approval_;
};
}
