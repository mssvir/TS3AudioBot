// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_NATIVE_BOT_LIFECYCLE_H
#define MSSV_NATIVE_BOT_LIFECYCLE_H

#include "mssv/native_bot_registry.h"
#include "mssv/native_local_media.h"
#include "mssv/ts_guarded_playback_owner.h"
#include <functional>
#include <stop_token>

namespace mssv::ts {

// Owner-thread lifetime of the transports, their identities and media.
// The service supplies trusted launch parameters and drives poll results.
// A leased connection cannot be disconnected or erased until the owner
// collects the worker completion. A failed cleanup retains the registration.
template<class Queue,class Reactor,std::size_t Capacity>
class NativeBotLifecycle final {
    static_assert(Queue::has_slot_per_connection,
        "A retired transport must always have a slot for its decoder cleanup");
public:
    using PollSet=typename Queue::PollSet;
    using Time=typename PollSet::Time;
    using Bot=typename PollSet::Bot;
    using Owner=GuardedPlaybackOwner<Queue,Reactor>;
    using TransportReactor=Reactor;
    using Registry=NativeBotRegistry<PollSet,Capacity>;
    enum class Stop { stopped,pending,missing,stale,busy,cleanup_failed };
    using RetryLaunch=std::optional<ReconnectLaunch>(*)(void*,BotRegistration,Time);
    // Called during ordered authenticated command delivery. Observers may
    // copy intents only; apply them after drive_transport has returned.
    using CommandObserver=void(*)(void*,BotRegistration,const ConnectionPollItem&,
        Type,std::uint16_t,const CommandSessionMessage&,std::string_view) noexcept;

    [[nodiscard]] PollSet& connections() noexcept {return connections_;}
    [[nodiscard]] Queue& queue() noexcept {return queue_;}
    [[nodiscard]] Reactor& reactor() noexcept {return reactor_;}
    [[nodiscard]] typename Owner::Bindings& bindings() noexcept {return bindings_;}
    [[nodiscard]] const Registry& registry() const noexcept {return registry_;}

    [[nodiscard]] std::optional<BotRegistration> create(std::unique_ptr<Identity> identity,
        const PublicPoint& pin,const ReconnectConfig& reconnect,std::uint64_t channel,
        std::string_view name,std::string_view display_server,Time now,bool keepalive=true)
    {
        ClientUid uid{};
        if(registry_.closing()||registry_.size()==Capacity||!identity||!channel||
            !identity->uid(uid))return {};
        auto slot=std::make_unique<Slot>(std::move(identity),pin,reconnect,keepalive);
        const auto bot=registry_.attach(slot->transport,name,display_server,now);
        if(!bot)return {};
        slot->playback.emplace(connections_,bindings_,slot->media,*registry_.transport(*bot),
            channel,std::string_view(uid.data(),uid.size()));
        slots_[bot->id]=std::move(slot);
        return bot;
    }

    [[nodiscard]] Owner* playback(BotRegistration bot) noexcept
    {
        if(registry_.by_id(bot.id)!=bot)return nullptr;
        return &*slots_[bot.id]->playback;
    }

    // Arguments are already admitted by the caller's media policy. Own
    // them until the worker returns; borrowed parser/command views expire.
    [[nodiscard]] typename Owner::Start start_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,audio::FfmpegArgs args)
    {return queue_media(bot,now,deadline,executable,std::move(args),audio::FfmpegDescriptor{});}

    [[nodiscard]] typename Owner::Start start_file_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,audio::FfmpegDescriptor input,audio::FfmpegFileFormat format,std::int64_t offset_ms=0)
    {
        using Start=typename Owner::Start;
        auto args=audio::ffmpeg_file_pipe_args(format,offset_ms);
        if(!input||!args)return Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,std::move(*args),std::move(input));
    }

    [[nodiscard]] typename Owner::Start start_local_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,audio::LocalMediaInput input)
    {
        auto args=audio::ffmpeg_file_pipe_args(input.file.format(),input.offset_ms);
        if(!input.root||!args)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,std::move(*args),audio::FfmpegDescriptor{},std::move(input));
    }

    // Trusted application callback, invoked once on the existing media
    // startup worker. Return an exclusively owned, read-only regular fd;
    // the existing process ABI validates it before FFmpeg receives stdin.
    using PrepareFile=std::function<audio::FfmpegDescriptor(std::stop_token,Time)>;
    using PrepareTypedFile=std::function<audio::PreparedMediaFile(std::stop_token,Time)>;
    [[nodiscard]] typename Owner::Start start_prepared_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,audio::FfmpegFileFormat format,PrepareFile prepare)
    {
        auto args=audio::ffmpeg_file_pipe_args(format);
        if(!args||!prepare)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,std::move(*args),audio::FfmpegDescriptor{},{},std::move(prepare));
    }

    // The existing startup worker resolves the source and container together.
    // Only its typed descriptor can select a pipe-only decoder profile.
    [[nodiscard]] typename Owner::Start start_prepared_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,PrepareTypedFile prepare)
    {
        if(!prepare)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,{},audio::FfmpegDescriptor{},{},{},0,std::move(prepare));
    }

    // Only the trusted prepared HLS adapter supplies MPEG-TS bytes.
    [[nodiscard]] typename Owner::Start start_prepared_hls(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,PrepareFile prepare)
    {
        if(!prepare)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,audio::ffmpeg_hls_ts_pipe_args(),
            audio::FfmpegDescriptor{},{},std::move(prepare));
    }

    // The ICY producer owns networking; the decoder worker owns startup.
    [[nodiscard]] typename Owner::Start start_icy_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,unsigned interval)
    {
        if(!interval||interval>1024*1024)return Owner::Start::decoder_failed;
        auto args=audio::ffmpeg_file_pipe_args(audio::FfmpegFileFormat::mp3);
        if(!args)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,std::move(*args),audio::FfmpegDescriptor{},{},{},interval);
    }

    // Live HLS startup uses the same guarded decoder work queue. The
    // worker constructs only the forced pipe demuxer and owns startup;
    // input must not be accessed until publish_media succeeds.
    [[nodiscard]] typename Owner::Start start_live_hls_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,std::uint64_t generation,audio::FfmpegFileFormat format,
        std::uint64_t discontinuity)
    {
        if(!generation||(format!=audio::FfmpegFileFormat::mpegts&&format!=audio::FfmpegFileFormat::m4a))
            return Owner::Start::decoder_failed;
        auto args=audio::ffmpeg_file_pipe_args(format);
        if(!args)return Owner::Start::decoder_failed;
        return queue_media(bot,now,deadline,executable,std::move(*args),audio::FfmpegDescriptor{},{},{},0,{},
            HlsLaunch{generation,format,discontinuity});
    }

    [[nodiscard]] bool connect(BotRegistration bot,Time now,const ReconnectLaunch& launch) noexcept
    {
        auto* owner=playback(bot);
        if(!owner||registry_.closing()||!owner->media_clean()||
            !registry_.start(bot,now,launch))return false;
        if(owner->adopt(now))return true;
        const auto handle=*registry_.transport(bot);
        if(const auto plan=connections_.snapshot(handle,now))
            (void)connections_.stop(handle,plan->epoch);
        return false;
    }

    [[nodiscard]] bool retry(BotRegistration bot,std::uint64_t old_epoch,Time now,
        const ReconnectLaunch& launch) noexcept
    {
        auto* owner=playback(bot);
        return owner&&!registry_.closing()&&owner->retry(old_epoch,now,launch);
    }

    [[nodiscard]] Stop disconnect(BotRegistration bot,Time now)
    {
        const auto status=disconnect_transport(bot,now);
        return status==Stop::stopped?submit_cleanup(bot,now):status;
    }

    [[nodiscard]] Stop stop_media(BotRegistration bot,Time now)
    {
        auto* owner=playback(bot);
        if(!owner)return Stop::missing;
        if(!owner->retire_media(now))return disconnect(bot,now);
        return submit_cleanup(bot,now);
    }

    [[nodiscard]] Stop fail(BotRegistration bot,std::uint64_t epoch,Time now,ReconnectReason reason)
    {
        const auto handle=registry_.transport(bot);
        if(!handle)return Stop::missing;
        const auto plan=connections_.snapshot(*handle,now);
        if(!plan)return Stop::busy;
        auto& owner=*playback(bot);
        const auto status=owner.retire_transport(epoch,now,reason);
        if(status==Owner::Retire::stale)return Stop::stale;
        return status==Owner::Retire::retired?submit_cleanup(bot,now):Stop::cleanup_failed;
    }

    [[nodiscard]] Stop erase(BotRegistration bot,Time now)
    {
        const auto status=disconnect(bot,now);
        if(status!=Stop::stopped)return status;
        if(!registry_.release(bot,now,true))return Stop::cleanup_failed;
        slots_[bot.id].reset();
        return Stop::stopped;
    }

    // Apply the owner policy before processing HTTP or starting another
    // poll. An optional provider supplies trusted data only for a due retry.
    // Its views need to survive until retry() returns and must not reenter.
    [[nodiscard]] bool drive_transport(const typename Queue::Iteration& round,
        RetryLaunch prepare_retry=nullptr,void* context=nullptr,
        CommandObserver observer=nullptr,void* observer_context=nullptr)
    {
        if(round.error||round.polled.control_events||!round.completed.wake_ok)return false;
        using H=OwnedHandshakeStep;
        using Work=typename Queue::WorkKind;
        for(std::size_t i=0;i<round.completed.count;++i){
            const auto& completion=round.completed.items[i];
            if(!completion.released)return false;
            if(completion.kind==Work::media_start){
                if(!finish_start(completion,Time::clock::now()))return false;
                continue;
            }
            if(completion.state!=WorkerCompletionState::finished)return false;
            if(completion.kind==Work::media_cleanup){
                if(!finish_cleanup(completion))return false;
                continue;
            }
            if(!completion.step)return false;
            if(*completion.step==H::failed||*completion.step==H::invalid){
                if(!retire(completion.handle,completion.epoch,Time::clock::now()))return false;
            }
        }
        for(std::size_t i=0;i<round.count;++i)
            if(!dispatch(round.polled.items[i],round.dispatched[i],prepare_retry,context,
                observer,observer_context))return false;

        const auto now=Time::clock::now();
        for(std::size_t id=0;id<Capacity;++id){
            const auto bot=registry_.by_id(id);
            if(!bot)continue;
            auto& owner=*playback(*bot);
            if(owner.pending()||owner.guard().state()!=ChannelPlaybackState::awaiting_snapshot)continue;
            std::array<char,normal_outgoing_limit> command{};
            switch(owner.request(now,command)){
            case TrackedSendStatus::staged:
            case TrackedSendStatus::busy:
            case TrackedSendStatus::not_ready:break;
            default:
                if(!accepted(disconnect(*bot,now)))return false;
            }
        }
        return true;
    }

    // The caller applies playlist and command decisions between transport
    // delivery and this audio tick, including invalidating stale launches.
    [[nodiscard]] bool run_audio(Time now)
    {
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        return ns>=0&&bindings_.run_ready(static_cast<std::uint64_t>(ns),now);
    }

    [[nodiscard]] bool shutdown()
    {
        registry_.close_admission();
        for(auto& slot:slots_)if(slot&&slot->decoder_start)slot->decoder_start->stop.request_stop();
        queue_.shutdown();
        const auto completed=queue_.collect();
        bool clean=completed.wake_ok&&queue_.outstanding()==0;
        using Work=typename Queue::WorkKind;
        for(std::size_t i=0;i<completed.count;++i){
            const auto& result=completed.items[i];
            clean=result.released&&clean;
            if(result.released&&result.kind==Work::media_cleanup&&result.cleanup_result==0)
                clean=finish_cleanup(result)&&clean;
        }
        for(std::size_t id=0;id<Capacity;++id){
            const auto bot=registry_.by_id(id);
            if(!bot)continue;
            auto& owner=*playback(*bot);
            owner.discard_media_start_after_join();
            slots_[id]->decoder_start.reset();
            const auto now=Time::clock::now();
            if(disconnect_transport(*bot,now)!=Stop::stopped){clean=false;continue;}
            // The poll has stopped. Reap any unfinished or cancelled jobs
            // after joining workers and before releasing their storage.
            if(owner.media_cleanup_pending()&&stop_decoder(&slots_[id]->media)==0)
                (void)owner.finish_media_cleanup();
            if(!owner.media_clean()||!registry_.release(*bot,now,true)){clean=false;continue;}
            slots_[id].reset();
        }
        return clean;
    }

private:
    struct HlsLaunch {
        std::uint64_t generation;
        audio::FfmpegFileFormat format;
        std::uint64_t discontinuity;
    };
    [[nodiscard]] typename Owner::Start queue_media(BotRegistration bot,Time now,Time deadline,
        std::string_view executable,audio::FfmpegArgs args,audio::FfmpegDescriptor input,
        std::optional<audio::LocalMediaInput> local={},PrepareFile prepare={},unsigned icy_interval=0,
        PrepareTypedFile prepare_typed={},std::optional<HlsLaunch> hls={})
    {
        using Start=typename Owner::Start;
        auto* owner=playback(bot);
        if(!owner||registry_.closing()||!owner->media_can_start(now))return Start::not_ready;
        if(deadline<=now||!audio::ffmpeg_valid_argv(executable,args)||
            (hls&&(input||local||prepare||prepare_typed||icy_interval)))return Start::decoder_failed;
        auto& slot=*slots_[bot.id];
        slot.decoder_start.emplace(DecoderStart{slot.media,std::string(executable),
            std::move(args),std::move(input),std::move(local),deadline,{},std::move(prepare),icy_interval,std::move(prepare_typed),hls});
        const auto result=owner->request_media_start(queue_,now,&DecoderStart::run,&*slot.decoder_start);
        if(result!=Start::pending)slot.decoder_start.reset();
        return result;
    }

    [[nodiscard]] static bool accepted(Stop result) noexcept
    {return result==Stop::stopped||result==Stop::pending;}

    [[nodiscard]] Stop disconnect_transport(BotRegistration bot,Time now) noexcept
    {
        const auto handle=registry_.transport(bot);
        if(!handle)return Stop::missing;
        const auto plan=connections_.snapshot(*handle,now);
        if(!plan)return Stop::busy;
        auto& owner=*playback(bot);
        if(plan->phase==ReconnectPhase::attempt||plan->phase==ReconnectPhase::connected){
            if(owner.retire_transport(plan->epoch,now,std::nullopt)!=Owner::Retire::retired)
                return Stop::cleanup_failed;
        }else if(plan->phase==ReconnectPhase::waiting&&!connections_.stop(*handle,plan->epoch)){
            return Stop::cleanup_failed;
        }
        // Explicit disconnect cancels any in-flight request after closing
        // the socket. Classified failures can recover the request separately.
        (void)connections_.recover(*handle,plan->epoch);
        return Stop::stopped;
    }

    static int stop_decoder(void* context) noexcept
    {return static_cast<NativePlaybackSession*>(context)->stop(100,1000);}

    [[nodiscard]] Stop submit_cleanup(BotRegistration bot,Time now)
    {
        auto& owner=*playback(bot);
        if(!owner.media_requested())return Stop::stopped;
        if(!owner.media_cleanup_pending())return Stop::cleanup_failed;
        const auto handle=*registry_.transport(bot);
        auto& slot=*slots_[bot.id];
        if(owner.media_starting()){
            slot.decoder_start->stop.request_stop();
            return queue_.hold_media_work(handle,now)?Stop::pending:Stop::cleanup_failed;
        }
        if(slot.cleanup_queued)return queue_.hold_media_work(handle,now)?Stop::pending:Stop::cleanup_failed;
        slot.cleanup_queued=queue_.submit_cleanup(handle,now,&stop_decoder,&slot.media);
        return slot.cleanup_queued?Stop::pending:Stop::cleanup_failed;
    }

    [[nodiscard]] bool finish_start(const typename Queue::Completion& result,Time now)
    {
        const auto bot=registration(result.handle);
        if(!bot)return false;
        auto& slot=*slots_[bot->id];
        if(!slot.decoder_start)return false;
        auto& owner=*slot.playback;
        const auto& job=*slot.decoder_start;
        const bool ok=result.state==WorkerCompletionState::finished&&result.start_result==0&&
            !job.stop.stop_requested()&&now<job.deadline;
        if(!owner.finish_media_start(result.epoch,result.attempt,ok))return false;
        slot.decoder_start.reset();
        return !owner.media_cleanup_pending()||accepted(submit_cleanup(*bot,now));
    }

    [[nodiscard]] bool finish_cleanup(const typename Queue::Completion& result) noexcept
    {
        const auto bot=registration(result.handle);
        if(!bot||!slots_[bot->id]->cleanup_queued)return false;
        slots_[bot->id]->cleanup_queued=false;
        return result.cleanup_result==0&&playback(*bot)->finish_media_cleanup();
    }

    [[nodiscard]] std::optional<BotRegistration> registration(ConnectionPollHandle handle) const noexcept
    {
        for(std::size_t id=0;id<Capacity;++id)
            if(const auto bot=registry_.by_id(id);bot&&registry_.transport(*bot)==handle)return bot;
        return {};
    }

    [[nodiscard]] bool retire(ConnectionPollHandle handle,std::uint64_t epoch,Time now)
    {
        const auto bot=registration(handle);
        const auto plan=connections_.snapshot(handle,now);
        // A terminal result from an old epoch cannot close a fresh socket.
        return !bot||!plan||plan->epoch!=epoch||accepted(disconnect(*bot,now));
    }

    struct Observation {
        CommandObserver receive;
        void* context;
        BotRegistration bot;
        const ConnectionPollItem& item;

        static void deliver(void* opaque,Type lane,std::uint16_t self,const CommandSessionMessage& message,
            std::string_view wire) noexcept
        {
            auto& observation=*static_cast<Observation*>(opaque);
            observation.receive(observation.context,observation.bot,observation.item,lane,self,message,wire);
        }
    };

    [[nodiscard]] typename Queue::CommandDrain drain(Owner& owner,const ConnectionPollItem& item,
        CommandObserver observer,void* context,BotRegistration bot)
    {
        // Allocated once for the owner, only when a command arrives.
        if(!commands_)commands_=std::make_unique<CommandBuffers>();
        Observation observation{observer,context,bot,item};
        return owner.drain(queue_,item,8,commands_->assembled,commands_->text,
            observer?&Observation::deliver:nullptr,&observation);
    }

    [[nodiscard]] bool dispatch(const ConnectionPollItem& item,const typename Queue::Dispatch& event,
        RetryLaunch prepare_retry,void* context,CommandObserver observer,void* observer_context)
    {
        using K=ConnectionDispatchKind;
        using H=OwnedHandshakeStep;
        using D=typename Queue::DrainStatus;
        const auto now=Time::clock::now();
        const auto bot=registration(item.handle);
        if(!bot)return true;
        auto& owner=*playback(*bot);
        const auto abort_attempt=[&]{return retire(item.handle,item.plan.epoch,now);};
        switch(event.connection.kind){
        case K::idle:
        case K::stale:return true;
        case K::work:return event.admission!=Queue::WorkAdmission::invalid_budget;
        case K::invalid:return false;
        case K::recover:(void)connections_.recover(item.handle,item.plan.epoch);return true;
        case K::transport_error:
        case K::report_failure:return abort_attempt();
        case K::confirm:return !connections_.current(item,now)||owner.confirm(item,now)||abort_attempt();
        case K::command:{
            const auto result=drain(owner,item,observer,observer_context,*bot);
            // A refused application message can revoke channel proof.
            if(result.status==D::stopped||result.status==D::invalid||result.status==D::failed)
                return retire(item.handle,item.plan.epoch,Time::clock::now());
            return true;
        }
        case K::io:{
            const auto& result=event.connection.io;
            if(!result)return false;
            if(result->step==H::failed||result->step==H::invalid)return abort_attempt();
            (void)bindings_.notify_after_send(item,event.connection);
            return true;
        }
        case K::retry:{
            if(!connections_.current(item,now))return true;
            if(prepare_retry)
                if(const auto launch=prepare_retry(context,*bot,now))
                    return retry(*bot,item.plan.epoch,now,*launch)||abort_attempt();
            return abort_attempt();
        }
        }
        return false;
    }

    struct CommandBuffers {
        std::array<std::uint8_t,CommandAssembly::message_capacity> assembled{};
        std::array<std::uint8_t,command_text_limit> text{};
    };

    struct DecoderStart {
        NativePlaybackSession& media;
        std::string executable;
        audio::FfmpegArgs args;
        audio::FfmpegDescriptor input;
        std::optional<audio::LocalMediaInput> local;
        Time deadline;
        std::stop_source stop;
        PrepareFile prepare;
        unsigned icy_interval=0;
        PrepareTypedFile prepare_typed;
        std::optional<HlsLaunch> hls;

        static int run(void* context,std::stop_token pool_stop) noexcept
        {
            auto& job=*static_cast<DecoderStart*>(context);
            if(pool_stop.stop_requested()||job.stop.stop_requested()||Time::clock::now()>=job.deadline)
                return ECANCELED;
            if(job.local){
                job.input=job.local->root->open_file(job.local->file);
                if(!job.input)return EACCES;
                if(pool_stop.stop_requested()||job.stop.stop_requested()||Time::clock::now()>=job.deadline)
                    return ECANCELED;
            }
            if(job.prepare||job.prepare_typed){
                // Bridge both cancellation domains for the entire fetch.
                std::stop_source combined;
                const std::stop_callback pool_cancel(pool_stop,[&]{combined.request_stop();});
                const std::stop_callback job_cancel(job.stop.get_token(),[&]{combined.request_stop();});
                try{
                    if(job.prepare_typed){
                        auto prepared=job.prepare_typed(combined.get_token(),job.deadline);
                        if(prepared.error)return prepared.error;
                        if(!prepared.input)return EACCES;
                        auto args=audio::ffmpeg_file_pipe_args(prepared.format);
                        if(!args||!audio::ffmpeg_valid_argv(job.executable,*args))return EINVAL;
                        job.input=std::move(prepared.input);
                        job.args=std::move(*args);
                    }else job.input=job.prepare(combined.get_token(),job.deadline);
                }
                catch(...){return EIO;}
                if(combined.stop_requested()||Time::clock::now()>=job.deadline)return ECANCELED;
                if(!job.input)return EACCES; // Never fall back to URL or empty stdin.
            }
            if(pool_stop.stop_requested()||job.stop.stop_requested()||Time::clock::now()>=job.deadline)
                return ECANCELED;
            std::array<const char*,256> argv{};
            for(std::size_t i=0;i<job.args.size();++i)argv[i]=job.args[i].c_str();
            const auto count=static_cast<std::uint32_t>(job.args.size());
            const auto outcome=job.hls?job.media.start_hls(job.executable.c_str(),job.hls->generation,
                job.hls->format,job.hls->discontinuity):
                job.input?job.media.start_file(job.executable.c_str(),argv.data(),count,job.input.get()):
                job.icy_interval?job.media.start_icy(job.executable.c_str(),argv.data(),count,job.icy_interval):
                job.media.start(job.executable.c_str(),argv.data(),count);
            if(outcome.status==MSSV_SESSION_STARTED)return 0;
            return outcome.error?outcome.error:EIO;
        }
    };

    struct Slot {
        Slot(std::unique_ptr<Identity> key,const PublicPoint& pin,const ReconnectConfig& reconnect,
            bool keepalive)
            :identity(std::move(key)),connection(*identity,pin,response,keepalive),transport(connection,reconnect){}

        std::unique_ptr<Identity> identity;
        std::array<char,normal_outgoing_limit> response{};
        typename Bot::Connection connection;
        Bot transport;
        NativePlaybackSession media{2,64000,NativePlaybackSession::Stderr::discard};
        std::optional<Owner> playback;
        std::optional<DecoderStart> decoder_start;
        bool cleanup_queued=false;
    };

    PollSet connections_{};
    Reactor reactor_{};
    Registry registry_{connections_};
    typename Owner::Bindings bindings_{connections_,reactor_};
    std::array<std::unique_ptr<Slot>,Capacity> slots_{};
    std::unique_ptr<CommandBuffers> commands_;
    // On exception/destruction, join the workers before destroying their
    // borrowed transport and identity storage.
    Queue queue_{connections_};
};
} // namespace mssv::ts
#endif
