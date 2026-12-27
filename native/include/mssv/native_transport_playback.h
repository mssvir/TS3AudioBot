// Licensed under OSL-3.0. Owner-thread handoff from a resolved playlist
// candidate to the existing TeamSpeak playback reactor.
#pragma once
#include "mssv/native_bot_lifecycle.h"
#include "mssv/native_play_manager.h"

namespace mssv::ts {
template<class Lifecycle>
class NativeTransportPlayback {
public:
    using Time=typename Lifecycle::Time;
    using Ticket=NativePlayManager::Ticket;
    using Revalidate=std::function<bool()>;
    enum class Result {idle,pending,published,ended,busy,stale,denied,input_rejected,failed,cleanup_failed};

    NativeTransportPlayback(Lifecycle& bots,BotRegistration bot,NativePlayManager& play,
        std::string executable):bots_(bots),bot_(bot),play_(play),executable_(std::move(executable)){}
    NativeTransportPlayback(const NativeTransportPlayback&)=delete;
    NativeTransportPlayback& operator=(const NativeTransportPlayback&)=delete;

    // The application binds the descriptor and revalidation callback to
    // this candidate and the invoking session. The descriptor must be an
    // exclusively owned, pre-opened audio file. Revalidation runs on the
    // owner thread and must not block or reenter. No URI is opened here.
    [[nodiscard]] Result begin(Ticket ticket,Time now,Time deadline,audio::FfmpegDescriptor input,
        audio::FfmpegFileFormat format,Revalidate revalidate,std::int64_t offset_ms=0)
    {
        if(offset_ms<0||offset_ms>audio::local_seek_max_ms)return Result::input_rejected;
        return begin_with(ticket,now,deadline,std::move(revalidate),static_cast<bool>(input),offset_ms,[&](const NativePlayResource&){
            return bots_.start_file_media(bot_,now,deadline,executable_,std::move(input),format,offset_ms);
        });
    }

    [[nodiscard]] Result begin_local(Ticket ticket,Time now,Time deadline,audio::LocalMediaInput input,
        Revalidate revalidate)
    {
        const bool available=static_cast<bool>(input.root);
        const auto offset=input.offset_ms;
        if(offset<0||offset>audio::local_seek_max_ms)return Result::input_rejected;
        return begin_with(ticket,now,deadline,std::move(revalidate),available,offset,[&](const NativePlayResource& resource){
            using Start=typename Lifecycle::Owner::Start;
            const auto admitted=native_utf16_to_utf8(resource.play_uri);
            if(!admitted||*admitted!=input.file.path())return Start::decoder_failed;
            return bots_.start_local_media(bot_,now,deadline,executable_,std::move(input));
        });
    }

    // Call after transport policy and before ticking audio. The caller
    // owns after-start and EOF hooks and must stop before dropping a route.
    [[nodiscard]] Result publish(Time now)
    {
        using Phase=NativePlayManager::Phase;
        using Start=typename Lifecycle::Owner::Start;
        if(!pending_)return Result::idle;
        const auto ticket=pending_->ticket;
        const bool current=ticket==play_.ticket()&&play_.phase()==Phase::starting;
        auto* owner=bots_.playback(bot_);
        if(!owner||owner->media_request_id()!=pending_->request){
            pending_.reset();
            if(current)(void)play_.stop(true);
            return Result::stale;
        }
        if(!current)return reject(now,Result::stale,false);
        if(now>=pending_->deadline)return reject(now,Result::failed,true);
        if(!pending_->revalidate())return reject(now,Result::denied,true);
        const auto result=owner->publish_media(now,pending_->position_ns);
        if(result==Start::pending)return Result::pending;
        if(result!=Start::started||!owner->token())return reject(now,Result::failed,true);
        if(play_.start_completed(ticket,owner->token()->generation)!=NativePlayManager::Outcome::accepted)
            return reject(now,Result::stale,false);
        pending_.reset();
        return Result::published;
    }

    [[nodiscard]] bool stop(Time now)
    {
        pending_.reset();
        const bool clean=retire(now);
        return play_.stop(clean)==NativePlayManager::Outcome::accepted;
    }

    // Close only the completed attachment. The logical cursor can select
    // its next item while the shared worker cleans the detached decoder.
    [[nodiscard]] Result end(Ticket attachment,Time now)
    {
        using Phase=NativePlayManager::Phase;
        using Outcome=NativePlayManager::Outcome;
        if(pending_||play_.phase()!=Phase::idle||play_.natural_end(attachment)!=Outcome::accepted)
            return Result::stale;
        if(!play_.take_end())return Result::failed;
        if(!retire(now)){
            (void)play_.stop(false);
            return Result::cleanup_failed;
        }
        const auto result=play_.end_hook_completed(play_.ticket());
        return result==Outcome::accepted||result==Outcome::empty?Result::ended:Result::failed;
    }
private:
    struct Pending {Ticket ticket;std::uint64_t request;Time deadline;Revalidate revalidate;std::uint64_t position_ns;};

    template<class Submit>
    [[nodiscard]] Result begin_with(Ticket ticket,Time now,Time deadline,Revalidate revalidate,bool input_available,std::int64_t offset_ms,Submit submit)
    {
        using Phase=NativePlayManager::Phase;
        using Start=typename Lifecycle::Owner::Start;
        const auto* candidate=play_.candidate();
        if(ticket!=play_.ticket()||play_.phase()!=Phase::before_start||!candidate)return Result::stale;
        if(pending_||play_.playing())return Result::busy;
        if(!revalidate||!revalidate())return Result::denied;
        const auto& resource=candidate->play_resource;
        const auto ticks=resource.play_info?resource.play_info->start_offset.value_or(ResourceTicks{}):ResourceTicks{};
        if(!input_available||resource.temporary_file||resource.temporary_file_path||resource.icy_stream||
            ticks!=ResourceTicks{offset_ms*10'000})return Result::input_rejected;
        if(deadline<=now)return Result::failed;
        const auto result=submit(resource);
        if(result==Start::not_ready)return Result::busy;
        if(result!=Start::pending)return Result::failed;
        const auto* owner=bots_.playback(bot_);
        if(!owner||!owner->media_request_id())return retire(now)?Result::failed:Result::cleanup_failed;
        if(play_.before_completed(ticket)!=NativePlayManager::Outcome::accepted)
            return retire(now)?Result::stale:Result::cleanup_failed;
        pending_.emplace(Pending{ticket,owner->media_request_id(),deadline,std::move(revalidate),
            static_cast<std::uint64_t>(offset_ms)*1'000'000});
        return Result::pending;
    }

    [[nodiscard]] bool retire(Time now)
    {
        using Stop=typename Lifecycle::Stop;
        const auto result=bots_.stop_media(bot_,now);
        return result==Stop::stopped||result==Stop::pending||result==Stop::missing;
    }
    [[nodiscard]] Result reject(Time now,Result reason,bool cancel_ticket)
    {
        pending_.reset();
        const bool clean=retire(now);
        if(cancel_ticket)(void)play_.stop(clean);
        return clean?reason:Result::cleanup_failed;
    }

    Lifecycle& bots_;
    const BotRegistration bot_;
    NativePlayManager& play_;
    const std::string executable_;
    std::optional<Pending> pending_;
};
} // namespace mssv::ts
