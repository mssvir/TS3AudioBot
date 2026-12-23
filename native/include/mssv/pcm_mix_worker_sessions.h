// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_PCM_MIX_WORKER_SESSIONS_H
#define MSSV_PCM_MIX_WORKER_SESSIONS_H

#include "mssv/pcm_client_mixer.h"
#include "mssv/pcm_managed_mixdown.h"
#include "mssv/shared_worker_pool.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>

namespace mssv {
// Owner-serialized, bounded PCM work across independent sessions. Each
// attachment has one in-flight or uncollected operation, so a mixer is
// never accessed concurrently by two workers or by the owner. The worker
// pool's completion mutex publishes result bytes before owner collection.
// Audio is copied at admission; callers retain no borrowed PCM pointers.
// This is an opt-in PCM boundary, not a network receive loop or jitter buffer.
template<std::size_t Sessions=8,std::size_t Senders=8,
         std::size_t Frames=8192,std::size_t Workers=2,bool ManagedPolicy=false>
class PcmMixWorkerSessions final {
    static_assert(Sessions>0&&Sessions<=32&&Workers>0&&Workers<=Sessions);
public:
    // The managed policy is opt-in and has a fixed sender buffer size.
    static_assert(!ManagedPolicy||Frames==PcmManagedMixdown<Senders>::sender_bytes/4);
    using Mixer=std::conditional_t<ManagedPolicy,PcmManagedMixdown<Senders>,PcmClientMixer<Senders,Frames>>;
    struct Token {
        std::size_t slot=Sessions;
        std::uint64_t generation=0;
        bool operator==(const Token&) const noexcept=default;
    };
    enum class Status {accepted,invalid,capacity,full,pulled,cancelled};
    struct Result {Status status;std::size_t bytes=0;};
    explicit PcmMixWorkerSessions(WorkerWake wake=nullptr,void* context=nullptr)
        :pool_(wake,context){}
    PcmMixWorkerSessions(const PcmMixWorkerSessions&)=delete;
    PcmMixWorkerSessions& operator=(const PcmMixWorkerSessions&)=delete;

    [[nodiscard]] std::optional<Token> begin() noexcept
    {
        if(generation_==std::numeric_limits<std::uint64_t>::max())return std::nullopt;
        for(std::size_t i=0;i<Sessions;++i){
            auto& s=slots_[i];
            if(s.generation)continue;
            s.mixer.reset();s.generation=++generation_;
            return Token{i,s.generation};
        }
        return std::nullopt;
    }
    // A close cannot race a worker or discard an uncollected result.
    [[nodiscard]] bool close(Token token) noexcept
    {
        auto* s=find(token);
        if(!s||s->state!=State::idle)return false;
        s->mixer.reset();s->generation=0;
        return true;
    }
    // A departure is owner-serialized and must not race pending/ready work.
    [[nodiscard]] bool remove_sender(Token token,std::uint16_t sender) noexcept
    {
        auto* s=find(token);
        return s&&s->state==State::idle&&sender&&s->mixer.remove(sender);
    }
    [[nodiscard]] bool submit_push(Token token,std::uint16_t sender,
        std::span<const std::uint8_t> pcm)
    {
        auto* s=find(token);
        if(!s||s->state!=State::idle||!sender||pcm.empty()||pcm.size()%4)return false;
        if constexpr(!ManagedPolicy)if(!valid_size(pcm.size()))return false;
        // The managed policy may accept a prefix of oversized aligned
        // input. Copy at most our bounded staging buffer, never the suffix.
        const auto bytes=std::min(pcm.size(),s->buffer.size());
        std::copy_n(pcm.begin(),bytes,s->buffer.begin());
        s->sender=sender;s->bytes=bytes;s->pull=false;
        return submit(*s);
    }
    // Requested length is a whole number of stereo LE16 frames.
    [[nodiscard]] bool submit_pull(Token token,std::size_t bytes)
    {
        auto* s=find(token);
        if(!s||s->state!=State::idle||!valid_size(bytes))return false;
        s->bytes=bytes;s->pull=true;
        return submit(*s);
    }
    // Collect pool completions after owner wake or its existing event
    // loop. No per-session thread, no blocking wait, no external callback.
    [[nodiscard]] std::size_t poll()
    {
        std::size_t count=0;
        while(const auto completion=pool_.take()){
            for(auto& s:slots_){
                if(s.state!=State::pending||s.job!=completion->token)continue;
                if(completion->state==WorkerCompletionState::cancelled)
                    s.result={Status::cancelled,0};
                s.state=State::ready;++count;break;
            }
        }
        return count;
    }
    // A short output span must not consume the ready result. No PCM
    // bytes are exposed until the completion has been collected by poll.
    [[nodiscard]] std::optional<Result> take(Token token,std::span<std::uint8_t> out={}) noexcept
    {
        auto* s=find(token);
        if(!s||s->state!=State::ready)return std::nullopt;
        const auto result=s->result;
        if(result.status==Status::pulled){
            if(out.size()<result.bytes)return std::nullopt;
            std::copy_n(s->buffer.begin(),result.bytes,out.begin());
        }
        s->state=State::idle;s->job=0;s->bytes=0;
        return result;
    }

private:
    enum class State {idle,pending,ready};
    struct Slot {
        Mixer mixer;
        std::array<std::uint8_t,Frames*4> buffer{};
        std::uint64_t generation=0,job=0;
        std::uint16_t sender=0;
        std::size_t bytes=0;
        State state=State::idle;
        bool pull=false;
        Result result{Status::invalid,0};
    };
    static bool valid_size(std::size_t bytes) noexcept
    {return bytes&&bytes%4==0&&bytes<=Frames*4;}
    Slot* find(Token token) noexcept
    {
        if(token.slot>=Sessions||!token.generation)return nullptr;
        auto& s=slots_[token.slot];
        return s.generation==token.generation?&s:nullptr;
    }
    bool submit(Slot& s)
    {
        if(job_==std::numeric_limits<std::uint64_t>::max())return false;
        s.job=++job_;s.state=State::pending;
        if(pool_.submit({s.job,&execute,&s}))return true;
        s.state=State::idle;s.job=0;return false;
    }
    static void execute(void* ptr,std::stop_token stop) noexcept
    {
        auto& s=*static_cast<Slot*>(ptr);
        if(stop.stop_requested()){s.result={Status::cancelled,0};return;}
        if(s.pull){
            const auto bytes=[&]() {
                if constexpr(ManagedPolicy)return s.mixer.read(s.buffer,0,s.bytes);
                else return s.mixer.pull(std::span{s.buffer}.first(s.bytes));
            }();
            s.result=bytes?Result{Status::pulled,*bytes}:Result{Status::invalid,0};
            return;
        }
        using Input=typename Mixer::Input;
        const auto input=std::span{s.buffer}.first(s.bytes);
        std::size_t accepted=0;
        const auto result=[&]() {
            if constexpr(ManagedPolicy){
                const auto written=s.mixer.write(s.sender,input);
                accepted=written.accepted_bytes;return written.status;
            }else{
                const auto status=s.mixer.push(s.sender,input);
                if(status==Input::accepted)accepted=s.bytes;
                return status;
            }
        }();
        switch(result){
        case Input::accepted:s.result={Status::accepted,accepted};break;
        case Input::invalid:s.result={Status::invalid,0};break;
        case Input::capacity:s.result={Status::capacity,0};break;
        case Input::full:s.result={Status::full,0};break;
        }
    }
    std::array<Slot,Sessions> slots_{};
    std::uint64_t generation_=0,job_=0;
    // Last member: shutdown/join completes before mixer storage is destroyed.
    SharedWorkerPool<Workers,Sessions> pool_;
};
} // namespace mssv
#endif
