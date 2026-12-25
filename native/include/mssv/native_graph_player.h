// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native generic Player graph; production transport-accepted reactor remains independent.
#pragma once
#include "mssv/native_playback_source.h"
#include "mssv/native_audio_codec_pipes.h"
#include "mssv/native_timed_audio_pipe.h"
#include "mssv/native_audio_values.h"
#include <limits>
#include <map>
namespace mssv {
class NativeGraphPlayer {
public:
    using Source=audio::PlayerSource;
    using Ticket=std::uint64_t;
    struct Event {
        enum class Type {end,update};
        Type type;Ticket attachment;NativeSongInfoChanged info{};
    };
private:
    audio::PassiveMergePipe merge_;
    audio::PreciseTimedPipe timed_{{48000,2,16}};
    audio::CheckActivePipe active_;
    audio::StallCheckPipe stall_;
    audio::VolumePipe volume_;
    audio::EncoderPipe encoder_;
    Source* primary_=nullptr;
    std::map<Ticket,Source*> extras_;
    Ticket serial_=0,pending_=0,attachment_=0;
    bool paused_=true,configured_=false,disposed_=false;
    std::optional<Event> end_,update_;
    std::array<Ticket,32> ended_extras_{};
    std::size_t extra_end_count_=0;
    Ticket next()noexcept{return serial_==std::numeric_limits<Ticket>::max()?0:++serial_;}
    void retire_primary(){
        attachment_=0;end_.reset();update_.reset();
        if(primary_){auto* old=std::exchange(primary_,nullptr);auto owned=merge_.remove(*old);}
    }
    void drain_extras()noexcept{
        for(std::size_t i=0;i<extra_end_count_;++i){
            auto it=extras_.find(ended_extras_[i]);if(it==extras_.end())continue;
            auto owned=merge_.remove(*it->second);extras_.erase(it);
        }
        extra_end_count_=0;
    }
public:
    explicit NativeGraphPlayer(int bitrate_kbps=48,float human_volume=50)
        :encoder_(ts::catalog::Codec::OpusMusic,std::clamp(bitrate_kbps,1,255)*1000){
        timed_.set_in(&merge_);timed_.set_out(&active_);active_.set_out(&stall_);
        stall_.set_out(&volume_);volume_.set_out(&encoder_);
        configured_=encoder_.valid()&&timed_.configure(20,5,encoder_.packet_size())&&set_volume(human_volume);
    }
    NativeGraphPlayer(const NativeGraphPlayer&)=delete;
    NativeGraphPlayer& operator=(const NativeGraphPlayer&)=delete;
    ~NativeGraphPlayer(){dispose();}
    [[nodiscard]] bool ready()const noexcept{return configured_&&!disposed_;}
    // Non-owning target. Owner must keep it alive and serialize every graph
    // mutation; no callback may reenter the player while read/write is active.
    void set_target(audio::PassiveConsumer* sink)noexcept{encoder_.set_out(sink);}
    [[nodiscard]] float volume()const noexcept{return factor_to_human_volume(volume_.volume());}
    bool set_volume(float human)noexcept{return std::isfinite(human)&&volume_.set_volume(human_volume_to_factor(human));}
    bool set_bitrate(int kbps)noexcept{return encoder_.set_bitrate(std::clamp(kbps,1,255)*1000);}
    void set_stall()noexcept{stall_.set_stall();}
    [[nodiscard]] bool paused()const noexcept{return paused_;}
    bool set_paused(bool value,std::uint64_t now)noexcept{
        if(!ready()||!timed_.set_paused(value,now))return false;
        paused_=value;return true;
    }
    [[nodiscard]] Ticket attachment()const noexcept{return attachment_;}
    [[nodiscard]] std::optional<ResourceTicks> length()const noexcept{return primary_?primary_->length():std::nullopt;}
    [[nodiscard]] std::optional<ResourceTicks> position()const noexcept{return primary_?primary_->position():std::nullopt;}
    // Async resolver/decoder startup belongs to the owner. Stale completions
    // never publish; the caller retains ownership of a rejected source.
    [[nodiscard]] Ticket begin_start(std::uint64_t now){
        if(!ready())return 0;
        (void)now;
        // Supersede only the pending startup. Keep the currently published
        // source alive until the replacement actually commits.
        auto id=next();if(!id)return 0;
        pending_=id;return pending_;
    }
    bool cancel_pending(std::uint64_t now){(void)now;if(!pending_)return false;pending_=0;return true;}
    bool complete_start(Ticket ticket,std::unique_ptr<Source>& source,std::uint64_t now){
        if(!ready()||!ticket||pending_!=ticket||!source)return false;
        auto id=next();if(!id)return false;
        retire_primary();
        if(!encoder_.reset()||!timed_.reset(now)||!set_paused(false,now)){(void)stop(now);return false;}
        auto* raw=source.get();
        raw->set_end_handler([this,id]{if(attachment_==id&&!pending_)end_=Event{Event::Type::end,id,{}};});
        raw->set_update_handler([this,id](const NativeSongInfoChanged& v){
            if(attachment_==id&&!pending_)update_=Event{Event::Type::update,id,v};
        });
        std::unique_ptr<audio::PassiveProducer> base(std::move(source));
        if(!merge_.add(base)){
            source.reset(static_cast<Source*>(base.release()));
            source->set_end_handler({});source->set_update_handler({});(void)stop(now);return false;
        }
        primary_=raw;attachment_=id;pending_=0;return true;
    }
    bool fail_start(Ticket ticket,std::uint64_t now){return ticket&&pending_==ticket&&cancel_pending(now);}
    bool stop(std::uint64_t now){
        pending_=0;retire_primary();drain_extras();
        bool ok=encoder_.reset();
        if(!merge_.size())ok=set_paused(true,now)&&ok;
        return ok;
    }
    bool stop_all(std::uint64_t now){
        pending_=0;retire_primary();merge_.clear();extras_.clear();extra_end_count_=0;
        auto paused=set_paused(true,now);return encoder_.reset()&&paused;
    }
    bool seek(ResourceTicks pos,std::uint64_t now){
        if(!primary_||pending_||pos.count()<0||!primary_->seek(pos))return false;
        end_.reset();update_.reset();
        return encoder_.reset()&&timed_.reset(now,static_cast<double>(pos.count())/10000000.);
    }
    bool mix_once(std::unique_ptr<Source>& source,std::uint64_t now){
        if(!ready()||!source||extras_.size()>=31)return false;
        auto id=next();if(!id||!set_paused(false,now))return false;
        auto* raw=source.get();
        raw->set_end_handler([this,id]{
            if(extra_end_count_<ended_extras_.size()&&
               std::find(ended_extras_.begin(),ended_extras_.begin()+extra_end_count_,id)==ended_extras_.begin()+extra_end_count_)
                ended_extras_[extra_end_count_++]=id;
        });
        raw->set_update_handler({});
        std::unique_ptr<audio::PassiveProducer> base(std::move(source));
        if(!merge_.add(base)){source.reset(static_cast<Source*>(base.release()));source->set_end_handler({});return false;}
        extras_.emplace(id,raw);return true;
    }
    // Call once per owner timer/readiness event. Extra sources are retired
    // only after the graph read returns, never from their own callback.
    audio::PreciseTimedPipe::Tick tick(std::uint64_t now){
        if(!ready())return {audio::PreciseTimedPipe::State::failed,0,{}};
        auto result=timed_.tick(now);drain_extras();
        if(!merge_.size())(void)set_paused(true,now);
        return result;
    }
    [[nodiscard]] std::optional<Event> take_event(){
        if(end_){auto value=std::move(end_);end_.reset();update_.reset();return value;}
        auto value=std::move(update_);update_.reset();return value;
    }
    void dispose()noexcept{
        if(disposed_)return;
        disposed_=true;paused_=true;pending_=attachment_=0;primary_=nullptr;end_.reset();update_.reset();
        encoder_.set_out(nullptr);merge_.clear();extras_.clear();extra_end_count_=0;
    }
};
} // namespace mssv
