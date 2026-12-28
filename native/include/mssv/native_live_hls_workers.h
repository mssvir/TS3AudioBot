// Licensed under OSL-3.0. R125 shared HLS transfer owner.
// A single serialized reactor owner drives this bounded pool for all sources.
#pragma once
#include "mssv/native_live_hls_fetch.h"
#include "mssv/native_live_hls_schedule.h"
#include "mssv/shared_worker_pool.h"

namespace mssv::audio {
template<std::size_t Workers=2,std::size_t Global=4,std::size_t PerOrigin=2,std::size_t Capacity=32>
class NativeLiveHlsWorkers final {
    static_assert(Workers>0&&Workers<=Global&&Global<=Capacity&&Capacity<=128);
    static_assert(PerOrigin>0&&PerOrigin<=Global);
public:
    using Schedule=NativeLiveHlsSchedule;
    using Fetcher=NativeLiveHlsFetch;
    using Clock=Fetcher::Clock;
    using Time=Clock::time_point;
    using E=NativeWebError;
    using Token=Schedule::Token;
    using Job=Schedule::Job;
    struct Handle {
        std::size_t index;
        std::uint64_t generation;
        bool operator==(const Handle&)const=default;
    };
    struct Completion {
        Token token;
        Schedule::Kind kind;
        E error=E::invalid;
        long status=0;
        NativeWebResponse manifest{};
        Fetcher::Prepared segment{};
    };
    explicit NativeLiveHlsWorkers(WorkerWake wake=nullptr,void* context=nullptr)
        :pool_(wake,context){}
    ~NativeLiveHlsWorkers(){shutdown();}
    NativeLiveHlsWorkers(const NativeLiveHlsWorkers&)=delete;
    NativeLiveHlsWorkers& operator=(const NativeLiveHlsWorkers&)=delete;

    // One fixed queue slot per registered source. Optional injected
    // callbacks are trusted fixture/transport seams, never chat inputs.
    [[nodiscard]] std::optional<Handle> admit(std::string_view root,std::string_view host,
        std::string_view ip,std::uint64_t epoch,Fetcher::Fetch fetch={},Fetcher::Stream stream={})
    {
        if(closing_||!healthy_||!epoch||generation_==std::numeric_limits<std::uint64_t>::max())return {};
        auto policy=Fetcher::admit(root,host,ip);if(!policy)return {};
        for(std::size_t i=0;i<Capacity;++i)if(!slots_[i]){
            auto slot=std::make_unique<Slot>(std::move(*policy),std::string(host),std::string(ip),
                epoch,generation_+1,std::move(fetch),std::move(stream));
            ++generation_;slots_[i]=std::move(slot);return Handle{i,generation_};
        }
        return {};
    }
    [[nodiscard]] bool can_submit(Handle handle)const noexcept
    {
        const auto* s=find(handle);
        return !closing_&&healthy_&&s&&!s->retired&&s->state==State::idle;
    }
    // A caller first reserves its unique idle queue slot, then begins the
    // passive schedule and submits the copied job. The absolute worker
    // deadline must correspond to the schedule's steady-clock deadline.
    [[nodiscard]] bool submit(Handle handle,Job job,bool include_init,Time deadline)
    {
        auto* s=find(handle);
        if(!can_submit(handle)||!s||job.token.epoch!=s->epoch||!job.token.id||
            job.token.id<=s->last_id||job.url.empty()||job.url.size()>2048)return false;
        if(job.kind==Schedule::Kind::manifest){
            if(job.segment||include_init)return false;
        }else if(job.kind==Schedule::Kind::segment){
            if(!job.segment||job.segment->url!=job.url||job.segment->init_url.size()>2048)return false;
        }else return false;
        s->stop.emplace();
        s->last_id=job.token.id;s->job.emplace(std::move(job));s->deadline=deadline;
        s->include_init=include_init;s->cancel_reason=E::none;s->state=State::queued;
        return true;
    }
    // Called on common worker wake, deadline or credit release. Round
    // robin across sources; a saturated origin never blocks other origins.
    [[nodiscard]] bool service(Time now)
    {
        if(closing_||!healthy_)return false;
        while(auto c=pool_.take()){
            std::size_t index=0;
            for(;index<Capacity;++index)if(slots_[index]&&slots_[index]->state==State::running&&
                slots_[index]->work_id==c->token)break;
            if(index==Capacity){healthy_=false;return false;}
            auto& s=*slots_[index];
            if(s.retired){destroy(index);continue;}
            if(s.cancel_reason!=E::none)set_error(s,s.cancel_reason);
            else if(c->state==WorkerCompletionState::cancelled||!s.result)set_error(s,E::cancelled);
            s.stop.reset();s.state=State::ready;
        }
        for(auto& slot:slots_)if(slot){
            auto& s=*slot;
            if(s.state==State::queued&&now>=s.deadline){
                set_error(s,E::timeout);s.stop.reset();s.state=State::ready;
            }else if(s.state==State::running&&s.cancel_reason==E::none&&now>=s.deadline){
                s.cancel_reason=E::timeout;(void)s.stop->request_stop();
            }
        }
        const auto start=cursor_;
        for(std::size_t n=0;n<Capacity&&used_<Global;++n){
            const auto index=(start+n)%Capacity;
            if(!slots_[index])continue;
            auto& s=*slots_[index];
            if(s.state!=State::queued||origin_used(s)>=PerOrigin)continue;
            if(work_id_==std::numeric_limits<std::uint64_t>::max()){healthy_=false;return false;}
            const auto id=work_id_+1;
            s.work_id=id;s.state=State::running;
            if(!pool_.submit({id,&run,&s})){s.state=State::queued;s.work_id=0;break;}
            work_id_=id;s.credited=true;++used_;cursor_=(index+1)%Capacity;
        }
        return true;
    }
    [[nodiscard]] std::optional<Time> next_deadline()const noexcept
    {
        std::optional<Time> due;
        if(closing_)return due;
        for(const auto& slot:slots_)if(slot&&
            (slot->state==State::queued||(slot->state==State::running&&slot->cancel_reason==E::none)))
            if(!due||slot->deadline<*due)due=slot->deadline;
        return due;
    }
    [[nodiscard]] std::size_t credits_used()const noexcept{return used_;}
    [[nodiscard]] bool ready(Handle handle)const noexcept
    {const auto* s=find(handle);return s&&s->state==State::ready&&!s->retired;}
    // Move the result into the reactor, but retain the global/origin credit
    // until it destroys the data or downstream consumes its descriptors.
    [[nodiscard]] std::optional<Completion> take(Handle handle)
    {
        auto* s=find(handle);
        if(!s||!ready(handle)||!s->result)return {};
        auto result=std::move(s->result);
        s->result.reset();s->state=State::leased;
        return result;
    }
    [[nodiscard]] bool release(Handle handle,Token token)noexcept
    {
        auto* s=find(handle);
        if(!s||s->state!=State::leased||!s->job||s->job->token!=token)return false;
        if(s->retired){destroy(handle.index);return true;}
        return_credit(*s);s->job.reset();s->state=State::idle;s->work_id=0;s->cancel_reason=E::none;
        return true;
    }
    // Running cancellation never returns the credit early. A leased
    // descriptor is already outside worker custody; its owner must close it.
    [[nodiscard]] bool cancel(Handle handle,Token token)noexcept
    {
        auto* s=find(handle);
        if(!s||!s->job||s->job->token!=token||s->retired)return false;
        if(s->state==State::running){
            if(s->cancel_reason==E::none)s->cancel_reason=E::cancelled;
            (void)s->stop->request_stop();return true;
        }
        if(s->state==State::queued||s->state==State::ready){
            set_error(*s,E::cancelled);s->stop.reset();s->state=State::ready;return true;
        }
        return false;
    }
    [[nodiscard]] bool retire(Handle handle)noexcept
    {
        auto* s=find(handle);if(!s)return false;
        if(s->state==State::running){
            s->retired=true;s->cancel_reason=E::cancelled;(void)s->stop->request_stop();
        }else if(s->state==State::leased)s->retired=true;
        else destroy(handle.index);
        return true;
    }
    // Serialized final teardown; the caller closes any leased descriptors.
    // No new work is admitted after shutdown, and contexts outlive workers.
    void shutdown()
    {
        if(closing_)return;
        closing_=true;
        for(auto& s:slots_)if(s&&s->stop)(void)s->stop->request_stop();
        pool_.shutdown();
        for(auto& s:slots_)s.reset();
        used_=0;
    }
private:
    enum class State {idle,queued,running,ready,leased};
    struct Slot {
        Slot(Fetcher p,std::string h,std::string i,std::uint64_t e,std::uint64_t g,
            Fetcher::Fetch f,Fetcher::Stream b)
            :policy(std::move(p)),host(std::move(h)),ip(std::move(i)),epoch(e),generation(g),
            fetch(std::move(f)),stream(std::move(b)){}
        const Fetcher policy;
        const std::string host,ip;
        const std::uint64_t epoch,generation;
        const Fetcher::Fetch fetch;
        const Fetcher::Stream stream;
        std::optional<Job> job;
        std::optional<Completion> result;
        std::optional<std::stop_source> stop;
        Time deadline{};
        State state=State::idle;
        E cancel_reason=E::none;
        std::uint64_t last_id=0,work_id=0;
        bool credited=false,retired=false,include_init=false;
    };
    Slot* find(Handle h)noexcept
    {return h.index<Capacity&&slots_[h.index]&&slots_[h.index]->generation==h.generation?slots_[h.index].get():nullptr;}
    const Slot* find(Handle h)const noexcept
    {return h.index<Capacity&&slots_[h.index]&&slots_[h.index]->generation==h.generation?slots_[h.index].get():nullptr;}
    std::size_t origin_used(const Slot& candidate)const noexcept
    {
        std::size_t n=0;
        // Exact HTTPS origin plus conservative shared-IP limit.
        for(const auto& s:slots_)if(s&&s->credited&&(s->host==candidate.host||s->ip==candidate.ip))++n;
        return n;
    }
    void return_credit(Slot& s)noexcept
    {if(s.credited){s.credited=false;--used_;}}
    void destroy(std::size_t index)noexcept
    {return_credit(*slots_[index]);slots_[index].reset();}
    static void set_error(Slot& s,E e)noexcept
    {s.result.emplace(Completion{s.job->token,s.job->kind,e});}
    // Only the worker touches result during running. Pool completion
    // publication synchronizes this write with the serialized owner.
    static void run(void* context,std::stop_token pool_stop)noexcept
    {
        auto& s=*static_cast<Slot*>(context);
        const std::stop_callback stopped(pool_stop,[&]{(void)s.stop->request_stop();});
        const auto stop=s.stop->get_token();
        const auto& job=*s.job;
        Completion out{job.token,job.kind};
        try{
            if(stop.stop_requested())out.error=E::cancelled;
            else if(job.kind==Schedule::Kind::manifest){
                out.manifest=s.fetch?s.policy.manifest(job.url,stop,s.deadline,s.fetch):
                    s.policy.manifest(job.url,stop,s.deadline);
                out.error=out.manifest.error;out.status=out.manifest.status;
            }else{
                out.segment=s.stream?s.policy.segment(*job.segment,s.include_init,stop,s.deadline,s.stream):
                    s.policy.segment(*job.segment,s.include_init,stop,s.deadline);
                out.error=out.segment.error;out.status=out.segment.status;
            }
        }catch(...){out=Completion{job.token,job.kind,E::network};}
        s.result.emplace(std::move(out));
    }
    std::array<std::unique_ptr<Slot>,Capacity> slots_{};
    SharedWorkerPool<Workers,Global> pool_;
    std::size_t cursor_=0,used_=0;
    std::uint64_t generation_=0,work_id_=0;
    bool closing_=false,healthy_=true;
};
}
