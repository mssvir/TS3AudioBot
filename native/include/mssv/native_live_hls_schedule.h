// Licensed under OSL-3.0. R125 passive HLS job and deadline scheduler.
// One serialized reactor owner; workers receive copied jobs, never this object.
#pragma once
#include "mssv/native_live_hls_cursor.h"
#include <memory>

namespace mssv::audio {
class NativeLiveHlsSchedule final {
public:
    using Hls=NativeLiveHlsManifest;
    using Cursor=NativeLiveHlsCursor;
    using Tick=std::uint64_t; // steady-clock milliseconds, supplied by owner
    enum class Kind {manifest,segment};
    enum class State {running,finished,failed,cancelled};
    enum class Failure {none,network,timeout,http,stale,policy,partial};
    struct Token {
        std::uint64_t epoch,id;
        bool operator==(const Token&)const=default;
    };
    struct Job {
        Token token;
        Kind kind;
        std::string url;
        std::optional<Hls::Segment> segment;
        Tick deadline;
    };
    static constexpr Tick manifest_timeout=10000,segment_timeout=15000;
    static constexpr unsigned max_attempts=3;
    // Allow time for real-time consumption and a bounded previous-decoder
    // drain at discontinuity. Network work retains its shorter deadline.
    static constexpr Tick delivery_overhead=90000;
    [[nodiscard]] static std::unique_ptr<NativeLiveHlsSchedule> admit(
        std::string_view root,std::string_view host,std::string_view ip,
        std::uint64_t epoch,unsigned ceiling,Tick now)
    {
        auto parser=Hls::admit(root,host,ip);
        if(!parser||!epoch||!ceiling)return {};
        return std::unique_ptr<NativeLiveHlsSchedule>(new NativeLiveHlsSchedule(
            std::move(*parser),std::string(root),epoch,ceiling,now));
    }
    NativeLiveHlsSchedule(const NativeLiveHlsSchedule&)=delete;
    NativeLiveHlsSchedule& operator=(const NativeLiveHlsSchedule&)=delete;
    [[nodiscard]] State state()const noexcept{return state_;}
    [[nodiscard]] Failure error()const noexcept{return error_;}

    // The owner reserves its bounded queue slot BEFORE begin(), and
    // a global/origin credit before network dispatch. No request is
    // started merely by querying readiness or the next wake.
    [[nodiscard]] std::optional<Kind> ready(Tick now)const noexcept
    {
        if(state_!=State::running||active_)return {};
        if(retry_)return now>=retry_due_?retry_:std::nullopt;
        if(!have_media_||now>=reload_due_){
            if(!ended_manifest_)return Kind::manifest;
        }
        if(!cursor_.waiting_for_reload()&&!cursor_.finished()&&have_media_)return Kind::segment;
        return {};
    }
    [[nodiscard]] std::optional<Tick> next_wake(Tick now)const noexcept
    {
        if(state_!=State::running)return {};
        if(active_)return active_->expired?std::nullopt:std::optional<Tick>{active_->deadline};
        if(ready(now))return now;
        if(retry_)return retry_due_;
        if(!ended_manifest_)return reload_due_;
        return {};
    }
    [[nodiscard]] std::optional<Job> begin(Tick now)
    {
        const auto kind=ready(now);
        if(!kind)return {};
        if(counter_==std::numeric_limits<std::uint64_t>::max()||
            now==std::numeric_limits<Tick>::max()){terminate(Failure::policy);return {};}
        std::optional<Cursor::Ticket> segment_ticket;
        if(*kind==Kind::segment){
            segment_ticket=cursor_.begin();
            if(!segment_ticket){terminate(Failure::policy);return {};}
        }
        const Token token{epoch_,counter_+1};
        const auto deadline=add(now,*kind==Kind::manifest?manifest_timeout:segment_timeout);
        try{
            Job job{token,*kind,{},std::nullopt,deadline};
            if(segment_ticket){
                const auto* segment=cursor_.segment(*segment_ticket);
                if(!segment){terminate(Failure::policy);return {};}
                job.segment=*segment;job.url=segment->url;
            }else job.url=manifest_url_;
            active_=Active{token,*kind,segment_ticket,now,deadline,false,false};
            ++counter_;++attempts_;retry_.reset();
            return job;
        }catch(...){
            terminate(Failure::policy);
            return {};
        }
    }

    // Signal cancellation once. Keep the outstanding credit until the
    // worker has actually returned; no replacement job while it is active.
    [[nodiscard]] std::optional<Token> take_timeout(Tick now)noexcept
    {
        if(state_!=State::running||!active_||active_->expired||now<active_->deadline)return {};
        active_->expired=true;return active_->token;
    }

    // The worker is already reaped and the HTTP status/MIME/egress have
    // been admitted by the transport. Parse only the bounded manifest body.
    [[nodiscard]] bool complete_manifest(Token token,Tick now,std::string_view body)
    {
        if(!matches(token,Kind::manifest))return false;
        if(expired(now)){retry_active(now,Failure::timeout);return true;}
        try{
            auto p=parser_.parse(manifest_url_,body);
            if(!p){terminate(Failure::policy);return true;}
            if(!p->variants.empty()){
                if(selected_variant_||have_media_){terminate(Failure::policy);return true;}
                const auto choice=Cursor::select_variant(*p,ceiling_);
                if(!choice){terminate(Failure::policy);return true;}
                manifest_url_=std::move(p->variants[*choice].url);
                selected_variant_=true;
                active_.reset();attempts_=0;reload_due_=now;
                return true;
            }
            const auto start=active_->start;
            const auto end=p->end;
            const auto result=cursor_.apply(std::move(*p));
            if(result==Cursor::Update::stale){retry_active(now,Failure::stale);return true;}
            if(result!=Cursor::Update::accepted&&result!=Cursor::Update::unchanged){
                terminate(Failure::policy);return true;
            }
            const Tick target=static_cast<Tick>(cursor_.target_seconds())*1000;
            if(result==Cursor::Update::accepted)last_change_=now;
            else if(cursor_.waiting_for_reload()&&now>=add(last_change_,3*target)){
                terminate(Failure::stale);return true;
            }
            have_media_=true;ended_manifest_=end;
            // RFC 8216 reload cadence measured from the preceding request
            // start: target duration on change, half target on no change.
            reload_due_=add(start,result==Cursor::Update::unchanged?target/2:target);
            active_.reset();attempts_=0;
            if(cursor_.finished())state_=State::finished;
            return true;
        }catch(...){
            terminate(Failure::policy);return true;
        }
    }

    // A reaped, validated segment can be handed to the decoder. Transfer
    // and downstream deadlines are distinct. After this transition no
    // retry is safe: the decoder may have consumed part of the descriptor.
    [[nodiscard]] bool segment_ready(Token token,Tick now)noexcept
    {
        if(!matches(token,Kind::segment)||active_->delivering)return false;
        if(expired(now)){retry_active(now,Failure::timeout);return false;}
        if(!active_->segment){terminate(Failure::policy);return false;}
        const auto* segment=cursor_.segment(*active_->segment);
        if(!segment){terminate(Failure::policy);return false;}
        active_->delivering=true;
        active_->deadline=add(now,delivery_overhead+segment->duration_ms);
        return true;
    }

    // Commit point: downstream accepted the entire validated segment.
    // If already late, fail terminally rather than replay published bytes.
    [[nodiscard]] bool complete_segment(Token token,Tick now)noexcept
    {
        if(!matches(token,Kind::segment)||!active_->delivering)return false;
        if(expired(now)){terminate(Failure::partial);return true;}
        if(!active_->segment||!cursor_.accept(*active_->segment)){
            terminate(Failure::policy);return true;
        }
        active_.reset();attempts_=0;
        if(cursor_.finished())state_=State::finished;
        return true;
    }

    // Call only AFTER the transfer has stopped and its unpublished
    // partial storage has been destroyed. A partial published segment
    // is never retryable. HTTP retries are deliberately restricted.
    [[nodiscard]] bool fail_job(Token token,Tick now,Failure failure,long status=0)noexcept
    {
        if(state_!=State::running||!active_||active_->token!=token)return false;
        if(active_->delivering){terminate(Failure::partial);return true;}
        if(failure==Failure::partial||failure==Failure::policy||failure==Failure::none){
            terminate(failure==Failure::partial?failure:Failure::policy);return true;
        }
        if(expired(now))failure=Failure::timeout;
        if(failure==Failure::network||failure==Failure::timeout||failure==Failure::stale||
            (failure==Failure::http&&(status==408||status==429||status==500||
                status==502||status==503||status==504)))retry_active(now,failure);
        else terminate(failure);
        return true;
    }
    // Owner still must cancel/reap any worker and return its credit.
    void cancel()noexcept
    {
        if(state_!=State::running)return;
        state_=State::cancelled;active_.reset();retry_.reset();cursor_.cancel();
    }
private:
    struct Active {
        Token token;
        Kind kind;
        std::optional<Cursor::Ticket> segment;
        Tick start,deadline;
        bool expired,delivering;
    };
    NativeLiveHlsSchedule(Hls parser,std::string root,std::uint64_t epoch,unsigned ceiling,Tick now)
        :parser_(std::move(parser)),manifest_url_(std::move(root)),epoch_(epoch),ceiling_(ceiling),
        reload_due_(now),last_change_(now){}
    static Tick add(Tick a,Tick b)noexcept
    {
        const auto max=std::numeric_limits<Tick>::max();
        return b>max-a?max:a+b;
    }
    bool matches(Token token,Kind kind)const noexcept
    {return state_==State::running&&active_&&active_->token==token&&active_->kind==kind;}
    bool expired(Tick now)const noexcept{return active_->expired||now>=active_->deadline;}
    void retry_active(Tick now,Failure failure)noexcept
    {
        if(attempts_>=max_attempts){terminate(failure);return;}
        if(active_->segment&&!cursor_.abandon(*active_->segment)){terminate(Failure::policy);return;}
        retry_=active_->kind;active_.reset();
        retry_due_=add(now,attempts_==1?500:1000);
    }
    void terminate(Failure failure)noexcept
    {
        state_=State::failed;error_=failure;active_.reset();retry_.reset();cursor_.cancel();
    }
    Hls parser_;
    std::string manifest_url_;
    const std::uint64_t epoch_;
    const unsigned ceiling_;
    Cursor cursor_;
    State state_=State::running;
    Failure error_=Failure::none;
    std::optional<Active> active_;
    std::optional<Kind> retry_;
    Tick reload_due_,last_change_,retry_due_=0;
    std::uint64_t counter_=0;
    unsigned attempts_=0;
    bool selected_variant_=false,have_media_=false,ended_manifest_=false;
};
}
