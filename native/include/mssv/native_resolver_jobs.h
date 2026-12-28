// Licensed under OSL-3.0. Shared bounded resource-worker bridge.
// One pool per service, never one thread per bot. Serialized submit/take/
// cancel/shutdown owner; provider and admission callbacks must be thread-safe.
#pragma once
#include "mssv/native_resource_resolver.h"
#include "mssv/native_ffmpeg_process.h"
#include "mssv/shared_worker_pool.h"
#include "mssv/linux_worker_wake.h"
#include <map>
#include <limits>
namespace mssv {
using NativeResolverAudioPrepare=std::function<NativeResolveResult<audio::PreparedMediaFile>(const NativeResolveContext&,const NativePlayResource&)>;
struct NativeResolvedMedia {
    NativeAudioResource resource;
    std::optional<NativeSongInfo> song_info;
    audio::PreparedMediaFile audio;
};
using NativeResolverAudioLoad=std::function<NativeResolveResult<NativeResolvedMedia>(const NativeResolveContext&,const NativeAudioResource&)>;
template<std::size_t Workers=2,std::size_t Capacity=32>
class NativeResolverJobs {
public:
    using Clock=std::chrono::steady_clock;
    enum class Kind {link,playlist,by_id,search};
    struct Request{
        std::uint64_t route=0; // unique bot lifetime ID, assigned by service
        Kind kind=Kind::link;
        ResourceText link;
        std::optional<ResourceText> type;
        NativeAudioResource resource;
        std::function<bool(std::u16string_view)> admit;
        Clock::time_point deadline;
        bool metadata_only=false;
        bool prepare_audio=false;
    };
    struct Result{
        std::uint64_t token=0,route=0;
        NativeResolveError error=NativeResolveError::unavailable;
        std::optional<NativePlayResource> play;
        std::optional<NativePlaylist> playlist;
        bool cleanup_failed=false;
        std::optional<std::vector<NativeAudioResource>> search;
        std::optional<audio::PreparedMediaFile> audio;
        [[nodiscard]] bool ok()const noexcept{
            return error==NativeResolveError::none&&!cleanup_failed&&
                (unsigned(play.has_value())+unsigned(playlist.has_value())+unsigned(search.has_value())==1)&&
                (!audio||(play&&audio->input&&!audio->error));
        }
    };
    // Receives sole scratch custody, including on failure. Must either
    // remove the admitted scratch file or quarantine it in an external
    // owner for reconciliation. Never infer permission from a path string.
    // The callback and context outlive shutdown; invoked on worker threads.
    using Retire=bool(*)(void*,NativePlayResource&&)noexcept;
private:
    struct Job{
        Request request;
        Result result;
        std::shared_ptr<const NativeResourceResolver> resolver;
        Retire retire;
        void* retirement_context;
        NativeResolverAudioPrepare prepare;
        NativeResolverAudioLoad load_audio;
        std::stop_source stop;
        static void run(void* opaque,std::stop_token pool_stop)noexcept{
            auto& j=*static_cast<Job*>(opaque);
            std::stop_callback forward(pool_stop,[&j]{j.stop.request_stop();});
            try{
                NativeResolveContext c{j.stop.get_token(),j.request.deadline,j.request.admit,true};
                if(c.cancelled()){j.result.error=NativeResolveError::cancelled;return;}
                auto type=j.request.type?std::optional<std::u16string_view>(*j.request.type):std::nullopt;
                if(j.request.kind==Kind::playlist){
                    auto r=j.resolver->load_playlist(c,j.request.link,type);
                    j.result.error=r.error;j.result.playlist=std::move(r.value);
                }else if(j.request.kind==Kind::search){
                    if(!type){j.result.error=NativeResolveError::invalid;return;}
                    auto r=j.resolver->search(c,*type,j.request.link);
                    j.result.error=r.error;j.result.search=std::move(r.value);
                }else if(j.request.prepare_audio&&j.load_audio){
                    auto loaded=j.load_audio(c,j.request.resource);
                    j.result.error=loaded.error;
                    if(loaded.ok()){
                        auto& media=*loaded.value;
                        if(media.resource!=j.request.resource||!media.audio.input||media.audio.error){
                            j.result.error=NativeResolveError::rejected;
                        }else{
                            auto link=j.resolver->restore(c,media.resource);
                            if(!link.ok()||!c.admit(*link.value))j.result.error=link.ok()?NativeResolveError::rejected:link.error;
                            else{
                                NativePlayResource play{};
                                play.resource=std::move(media.resource);play.song_info=std::move(media.song_info);
                                play.play_uri=std::move(*link.value);
                                j.result.play.emplace(std::move(play));j.result.audio.emplace(std::move(media.audio));
                            }
                        }
                    }else if(j.result.error==NativeResolveError::none)j.result.error=NativeResolveError::internal_error;
                }else{
                    auto r=j.request.kind==Kind::by_id?j.resolver->load(c,j.request.resource):
                        j.resolver->load(c,j.request.link,type);
                    j.result.error=r.error;j.result.play=std::move(r.value);
                    if(j.result.play&&j.result.play->temporary_file){
                        // This bridge is not a temporary-file playback owner.
                        // A metadata-only command may keep canonical fields
                        // after retirement, never the temporary play URI.
                        auto resource=std::move(*j.result.play);j.result.play.reset();
                        NativePlayResource metadata{};
                        if(j.request.metadata_only){
                            metadata.resource=std::move(resource.resource);
                            metadata.play_info=std::move(resource.play_info);
                            metadata.song_info=std::move(resource.song_info);
                        }
                        if(!j.retire(j.retirement_context,std::move(resource))){
                            j.result.cleanup_failed=true;j.result.error=NativeResolveError::internal_error;return;
                        }
                        if(j.result.error==NativeResolveError::none){
                            if(j.request.metadata_only)j.result.play=std::move(metadata);
                            else j.result.error=NativeResolveError::unavailable;
                        }
                    }
                    if(j.request.metadata_only&&j.result.play){
                        // Canonical durable data never needs the current signed
                        // play URI, admitted scratch path or image payload.
                        j.result.play->play_uri.clear();
                        j.result.play->temporary_file_path.reset();
                        j.result.play->embedded_image.reset();
                    }
                    if(j.request.prepare_audio&&j.result.play&&j.result.error==NativeResolveError::none){
                        auto& play=*j.result.play;
                        auto prepared=j.prepare(c,play);
                        // A signed media URL is worker-private, including on
                        // failure. Publish a stable restore link only after
                        // the descriptor and its real metadata are ready.
                        play.play_uri.clear();
                        if(!prepared.ok()||!prepared.value->input||prepared.value->error){
                            j.result.error=prepared.ok()?NativeResolveError::internal_error:prepared.error;
                            j.result.play.reset();
                        }else{
                            auto link=j.resolver->restore(c,play.resource);
                            if(!link.ok()||!c.admit(*link.value)){
                                j.result.error=link.ok()?NativeResolveError::rejected:link.error;
                                j.result.play.reset();
                            }else{
                                play.play_uri=std::move(*link.value);
                                j.result.audio.emplace(std::move(*prepared.value));
                            }
                        }
                    }
                }
                if(j.result.error==NativeResolveError::cleanup_failed)j.result.cleanup_failed=true;
                if(c.cancelled()){
                    j.result.play.reset();j.result.playlist.reset();j.result.search.reset();j.result.audio.reset();
                    if(!j.result.cleanup_failed)j.result.error=NativeResolveError::cancelled;
                }
            }catch(...){
                if(j.result.play&&j.result.play->temporary_file)
                    j.result.cleanup_failed=!j.retire(j.retirement_context,std::move(*j.result.play));
                j.result.play.reset();j.result.playlist.reset();j.result.search.reset();j.result.audio.reset();j.result.error=NativeResolveError::internal_error;
            }
        }
    };
    std::shared_ptr<const NativeResourceResolver> resolver_;
    Retire retire_;
    void* retirement_context_;
    NativeResolverAudioPrepare prepare_;
    NativeResolverAudioLoad load_audio_;
    LinuxWorkerWake wake_;
    std::map<std::uint64_t,std::unique_ptr<Job>> jobs_;
    std::uint64_t serial_=0;
    bool preparing_=false;
    bool closed_=false,cleanup_failed_=false;
    SharedWorkerPool<Workers,Capacity> pool_; // joined before job contexts die
public:
    NativeResolverJobs(std::shared_ptr<const NativeResourceResolver> resolver,Retire retire,void* context=nullptr,
        NativeResolverAudioPrepare prepare={},NativeResolverAudioLoad load_audio={})
        :resolver_(std::move(resolver)),retire_(retire),retirement_context_(context),prepare_(std::move(prepare)),load_audio_(std::move(load_audio)),
         pool_(LinuxWorkerWake::notify,&wake_){}
    NativeResolverJobs(const NativeResolverJobs&)=delete;
    NativeResolverJobs& operator=(const NativeResolverJobs&)=delete;
    ~NativeResolverJobs(){shutdown();}
    [[nodiscard]] int fd()const noexcept{return wake_.fd();}
    [[nodiscard]] bool drain_wake()noexcept{return wake_.drain();}
    [[nodiscard]] bool cleanup_failed()const noexcept{return cleanup_failed_;}
    [[nodiscard]] std::optional<std::uint64_t> submit(Request request){
        if(closed_||cleanup_failed_||!resolver_||!retire_||wake_.fd()<0||!request.route||!request.admit||
            request.deadline<=Clock::now()||serial_==UINT64_MAX||jobs_.size()>=Capacity||
            request.link.size()>NativeResourceResolver::max_input||
            (request.prepare_audio&&((!prepare_&&!load_audio_)||preparing_||request.metadata_only||request.kind!=Kind::by_id))||
            (request.kind==Kind::search&&(!request.type||request.type->empty()||request.link.empty()))||
            (request.type&&request.type->size()>64))return {};
        auto token=++serial_;
        auto job=std::make_unique<Job>();
        job->request=std::move(request);job->result.token=token;job->result.route=job->request.route;
        job->resolver=resolver_;job->retire=retire_;job->retirement_context=retirement_context_;
        if(job->request.prepare_audio){job->prepare=prepare_;job->load_audio=load_audio_;}
        auto [it,inserted]=jobs_.emplace(token,std::move(job));if(!inserted)return {};
        if(!pool_.submit({token,&Job::run,it->second.get()})){jobs_.erase(it);return {};}
        if(it->second->request.prepare_audio)preparing_=true;
        return token;
    }
    [[nodiscard]] bool cancel(std::uint64_t token,std::uint64_t route){
        auto it=jobs_.find(token);if(it==jobs_.end()||it->second->request.route!=route)return false;
        it->second->stop.request_stop();return true;
    }
    [[nodiscard]] std::optional<Result> take(){
        auto completion=pool_.take();if(!completion)return {};
        auto it=jobs_.find(completion->token);if(it==jobs_.end())return {};
        auto& job=*it->second;
        auto result=std::move(job.result);
        if(job.request.prepare_audio)preparing_=false;
        if(result.cleanup_failed)cleanup_failed_=true;
        if(completion->state==WorkerCompletionState::cancelled||job.stop.stop_requested()||
            Clock::now()>=job.request.deadline){
            result.play.reset();result.playlist.reset();result.search.reset();result.audio.reset();
            if(!result.cleanup_failed)result.error=NativeResolveError::cancelled;
        }
        jobs_.erase(it);return result;
    }
    // Explicit shutdown joins cooperative callbacks. Completions remain
    // collectable. No arbitrary blocking provider can be forcibly stopped.
    void shutdown(){
        if(closed_)return;
        closed_=true;for(auto& [id,job]:jobs_){(void)id;job->stop.request_stop();}
        pool_.shutdown();
    }
};
}
