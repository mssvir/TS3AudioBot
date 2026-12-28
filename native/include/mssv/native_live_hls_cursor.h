// Licensed under OSL-3.0. R125 rolling manifest cursor.
// Serialized owner only. No I/O, timers, sleeps or per-stream threads.
#pragma once
#include "mssv/native_live_hls_manifest.h"

namespace mssv::audio {
class NativeLiveHlsCursor final {
public:
    using Hls=NativeLiveHlsManifest;
    using Segment=Hls::Segment;
    using Playlist=Hls::Playlist;
    enum class Update {accepted,unchanged,stale,gap,conflict,invalid,busy,closed};
    struct Ticket {
        std::uint64_t id,sequence;
        bool operator==(const Ticket&)const=default;
    };
    NativeLiveHlsCursor()=default;
    NativeLiveHlsCursor(const NativeLiveHlsCursor&)=delete;
    NativeLiveHlsCursor& operator=(const NativeLiveHlsCursor&)=delete;

    // Fixed ceiling supplied by owner, not a network bandwidth estimator.
    // Prefer highest admitted bandwidth under ceiling; ties by URL.
    [[nodiscard]] static std::optional<std::size_t> select_variant(
        const Playlist& p,unsigned ceiling)noexcept
    {
        if(!p.segments.empty()||p.variants.empty()||p.variants.size()>Hls::variant_limit)return {};
        std::optional<std::size_t> best;
        for(std::size_t i=0;i<p.variants.size();++i){
            const auto& v=p.variants[i];
            if(!v.bandwidth||v.bandwidth>ceiling)continue;
            if(!best||v.bandwidth>p.variants[*best].bandwidth||
                (v.bandwidth==p.variants[*best].bandwidth&&v.url<p.variants[*best].url))best=i;
        }
        return best;
    }

    // Only the owning parser's admitted Playlist may be submitted. No
    // refresh during an outstanding segment transfer; the owner serializes
    // completions and binds each cursor instance to its own session epoch.
    [[nodiscard]] Update apply(Playlist candidate)
    {
        if(cancelled_||window_.end)return Update::closed;
        if(active_)return Update::busy;
        if(!valid(candidate))return Update::invalid;
        const auto first=candidate.segments.front().sequence;
        const auto last=candidate.segments.back().sequence;
        if(window_.segments.empty()){
            // VOD starts at its first segment. Live starts at a bounded
            // three-segment tail (or the entire window if shorter).
            const auto n=candidate.segments.size();
            next_=candidate.segments[candidate.end||n<=3?0:n-3].sequence;
        }else{
            const auto old_first=window_.segments.front().sequence;
            const auto old_last=window_.segments.back().sequence;
            if(first<old_first||last<old_last)return Update::stale;
            if(candidate.target_seconds!=window_.target_seconds)return Update::conflict;
            // Do not silently jump over an unconsumed sequence.
            if(first>next_)return Update::gap;
            if(first<=old_last){
                for(auto seq=first;seq<=old_last;++seq){
                    if(!same(window_.segments[static_cast<std::size_t>(seq-old_first)],
                        candidate.segments[static_cast<std::size_t>(seq-first)]))return Update::conflict;
                }
            }else if(first!=old_last+1||
                !adjacent(window_.segments.back(),candidate.segments.front()))return Update::conflict;
            if(first==old_first&&last==old_last&&candidate.end==window_.end)return Update::unchanged;
        }
        window_=std::move(candidate);
        return Update::accepted;
    }

    [[nodiscard]] bool waiting_for_reload()const noexcept
    {return !cancelled_&&!active_&&!window_.segments.empty()&&!window_.end&&next_>window_.segments.back().sequence;}
    [[nodiscard]] bool finished()const noexcept
    {return !cancelled_&&!active_&&window_.end&&!window_.segments.empty()&&next_>window_.segments.back().sequence;}
    [[nodiscard]] unsigned target_seconds()const noexcept{return window_.target_seconds;}
    [[nodiscard]] std::optional<Ticket> begin()noexcept
    {
        if(cancelled_||active_||window_.segments.empty()||next_>window_.segments.back().sequence||
            next_<window_.segments.front().sequence||ticket_counter_==std::numeric_limits<std::uint64_t>::max())return {};
        active_=Ticket{++ticket_counter_,next_};
        return active_;
    }
    // Borrowed only until accept/abandon/cancel; never pass a borrowed view
    // to an asynchronous worker. The owner copies a bounded segment spec.
    [[nodiscard]] const Segment* segment(Ticket ticket)const noexcept
    {
        if(!active_||*active_!=ticket)return nullptr;
        return &window_.segments[static_cast<std::size_t>(next_-window_.segments.front().sequence)];
    }
    // Advance only after downstream accepts the complete validated segment.
    [[nodiscard]] bool accept(Ticket ticket)noexcept
    {
        if(!segment(ticket))return false;
        ++next_;active_.reset();return true;
    }
    // Retry gets a fresh ticket; late completion cannot advance this cursor.
    [[nodiscard]] bool abandon(Ticket ticket)noexcept
    {
        if(!segment(ticket))return false;
        active_.reset();return true;
    }
    void cancel()noexcept
    {
        cancelled_=true;active_.reset();window_=Playlist{};
    }
private:
    static bool same(const Segment& a,const Segment& b)noexcept
    {
        return a.sequence==b.sequence&&a.discontinuity==b.discontinuity&&a.url==b.url&&
            a.init_url==b.init_url&&a.container==b.container&&a.duration_ms==b.duration_ms;
    }
    static bool adjacent(const Segment& a,const Segment& b)noexcept
    {
        if(a.sequence==std::numeric_limits<std::uint64_t>::max()||b.sequence!=a.sequence+1||
            b.discontinuity<a.discontinuity||b.discontinuity-a.discontinuity>1)return false;
        return b.discontinuity!=a.discontinuity||(a.init_url==b.init_url&&a.container==b.container);
    }
    static bool valid(const Playlist& p)noexcept
    {
        if(!p.variants.empty()||p.segments.empty()||p.segments.size()>Hls::segment_limit||
            !p.target_seconds||p.target_seconds>60)return false;
        for(std::size_t i=0;i<p.segments.size();++i){
            const auto& s=p.segments[i];
            if(s.sequence==std::numeric_limits<std::uint64_t>::max()||s.url.empty()||
                s.url.size()>2048||s.init_url.size()>2048||!s.duration_ms||s.duration_ms>60000||
                (s.duration_ms+500u)/1000u>p.target_seconds)return false;
            if(s.container==Hls::Container::mpeg_ts){if(!s.init_url.empty())return false;}
            else if(s.container==Hls::Container::fragmented_mp4){if(s.init_url.empty())return false;}
            else return false;
            if(i&&!adjacent(p.segments[i-1],s))return false;
        }
        return true;
    }
    Playlist window_;
    std::uint64_t next_=0,ticket_counter_=0;
    std::optional<Ticket> active_;
    bool cancelled_=false;
};
}
