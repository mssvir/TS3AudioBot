// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CHANNEL_CACHE_H
#define MSSV_TS_CHANNEL_CACHE_H
#include "mssv/ts_channel_event.h"

namespace mssv::ts {
struct VisibleChannel {
    std::uint64_t id=0,parent=0;
    bool subscribed=false;
};
enum class ChannelCacheResult { inserted,updated,removed,unchanged,finished,stale_epoch,invalid,capacity,missing };
// Minimal parent/subscription routing index, not a complete managed Book.
// Initial list rows may arrive out of parent order. Validate the entire
// parent graph at list_finished before declaring it usable. Live changes
// are accepted only after that gate. No sibling ordering or names retained.
// Caller serializes authenticated ordered notifications, handles any
// incomplete result by resync, and coordinates client/decoder pruning.
template<std::size_t Capacity=256>
class ChannelCache final {
    static_assert(Capacity>0&&Capacity<=65535);
public:
    [[nodiscard]] bool begin(std::uint64_t epoch) noexcept
    {
        if(active_||epoch<=epoch_)return false;
        epoch_=epoch;active_=true;count_=0;finished_=false;incomplete_=false;return true;
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!active_||epoch!=epoch_)return false;
        active_=false;count_=0;finished_=false;incomplete_=false;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] bool incomplete() const noexcept {return incomplete_;}
    [[nodiscard]] bool ready() const noexcept {return active_&&finished_&&!incomplete_;}
    // During enumeration or after a failure this is only partial data.
    [[nodiscard]] std::optional<VisibleChannel> find(std::uint64_t id) const noexcept
    {
        const auto i=position(id);
        if(!active_||i==count_||entries_[i].id!=id)return std::nullopt;
        return entries_[i];
    }
    [[nodiscard]] ChannelCacheResult apply(std::uint64_t epoch,const ChannelEventView& event) noexcept
    {
        using R=ChannelCacheResult;using K=ChannelEventKind;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(incomplete_)return R::invalid;
        if(event.kind==K::list_finished){
            if(event.channel_id||finished_)return fail(R::invalid);
            for(std::size_t i=0;i<count_;++i)
                if(!valid_parent(entries_[i].id,entries_[i].parent))return fail(R::invalid);
            finished_=true;return R::finished;
        }
        if(!event.channel_id)return fail(R::invalid);
        if((event.kind==K::listed)==finished_)return fail(R::invalid);
        const auto i=position(event.channel_id);
        const bool exists=i<count_&&entries_[i].id==event.channel_id;
        switch(event.kind){
        case K::listed:
        case K::created:
            if(!event.parent_id||*event.parent_id==event.channel_id||exists)return fail(R::invalid);
            if(finished_&&!valid_parent(event.channel_id,*event.parent_id))return fail(R::invalid);
            if(count_==Capacity)return fail(R::capacity);
            std::move_backward(entries_.begin()+i,entries_.begin()+count_,entries_.begin()+count_+1);
            entries_[i]={event.channel_id,*event.parent_id,false};++count_;return R::inserted;
        case K::moved:
        case K::edited:
            if(!exists)return fail(R::missing);
            if(event.kind==K::moved&&!event.parent_id)return fail(R::invalid);
            if(!event.parent_id||entries_[i].parent==*event.parent_id)return R::unchanged;
            if(!valid_parent(event.channel_id,*event.parent_id))return fail(R::invalid);
            entries_[i].parent=*event.parent_id;return R::updated;
        case K::deleted:
            if(!exists)return fail(R::missing);
            for(std::size_t j=0;j<count_;++j)
                if(entries_[j].parent==event.channel_id)return fail(R::invalid);
            std::move(entries_.begin()+i+1,entries_.begin()+count_,entries_.begin()+i);
            entries_[--count_]={};return R::removed;
        case K::subscribed:
        case K::unsubscribed:
            if(!exists)return fail(R::missing);
            if(entries_[i].subscribed==(event.kind==K::subscribed))return R::unchanged;
            entries_[i].subscribed=event.kind==K::subscribed;return R::updated;
        case K::list_finished:break;
        }
        return fail(R::invalid);
    }

    // Apply one parsed notification batch atomically. Use a staged
    // fixed-size snapshot: no heap, but O(Capacity) temporary storage.
    // On any failure preserve previous entries and mark resync required.
    [[nodiscard]] ChannelCacheResult apply_batch(std::uint64_t epoch,
        std::span<const ChannelEventView> events) noexcept
    {
        using R=ChannelCacheResult;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(incomplete_)return R::invalid;
        if(events.empty()||events.size()>command_row_limit)return fail(R::invalid);
        auto staged=*this;
        R result=R::unchanged;
        for(const auto& event:events){
            const auto status=staged.apply(epoch,event);
            if(status==R::invalid||status==R::capacity||status==R::missing||status==R::stale_epoch)
                return fail(status);
            if(status!=R::unchanged)result=status;
        }
        *this=staged;return result;
    }
private:
    [[nodiscard]] ChannelCacheResult fail(ChannelCacheResult reason) noexcept
    {incomplete_=true;return reason;}
    [[nodiscard]] std::size_t position(std::uint64_t id) const noexcept
    {
        const auto it=std::lower_bound(entries_.begin(),entries_.begin()+count_,id,
            [](const VisibleChannel& channel,std::uint64_t key){return channel.id<key;});
        return static_cast<std::size_t>(it-entries_.begin());
    }
    // Walk at most count_ ancestors. A missing parent, self-reference
    // or cycle is invalid; root is ID zero and is not stored.
    [[nodiscard]] bool valid_parent(std::uint64_t child,std::uint64_t parent) const noexcept
    {
        for(std::size_t depth=0;parent&&depth<count_;++depth){
            if(parent==child)return false;
            const auto entry=find(parent);
            if(!entry)return false;
            parent=entry->parent;
        }
        return parent==0;
    }
    std::array<VisibleChannel,Capacity> entries_{};
    std::size_t count_=0;
    std::uint64_t epoch_=0;
    bool active_=false,finished_=false,incomplete_=false;
};
} // namespace mssv::ts
#endif
