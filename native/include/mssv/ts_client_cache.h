// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_CLIENT_CACHE_H
#define MSSV_TS_CLIENT_CACHE_H
#include "mssv/ts_client_event.h"

namespace mssv::ts {
struct VisibleClient {
    std::uint16_t client_id=0;
    std::uint64_t channel_id=0;
};
enum class ClientCacheResult { inserted,updated,removed,unchanged,stale_epoch,invalid,capacity,missing };
// Bounded per-session routing index, not a complete managed Book. The
// serialized owner must admit authenticated ordered notifications before
// applying them and handle resynchronization when incomplete() is true.
// No borrowed strings retained; sorted dense storage gives binary lookup
// and no per-event allocation. Capacity is a provisional deployment choice.
template<std::size_t Capacity=256>
class ClientCache final {
    static_assert(Capacity>0&&Capacity<=65535);
public:
    [[nodiscard]] bool begin(std::uint64_t epoch) noexcept
    {
        if(active_||epoch==0||epoch<=epoch_)return false;
        epoch_=epoch;active_=true;count_=0;incomplete_=false;return true;
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!active_||epoch!=epoch_)return false;
        active_=false;count_=0;incomplete_=false;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] bool incomplete() const noexcept {return incomplete_;}
    [[nodiscard]] std::optional<VisibleClient> find(std::uint16_t id) const noexcept
    {
        const auto i=position(id);
        if(!active_||i==count_||entries_[i].client_id!=id)return std::nullopt;
        return entries_[i];
    }
    [[nodiscard]] ClientCacheResult apply(std::uint64_t epoch,const ClientEventView& event) noexcept
    {
        using R=ClientCacheResult;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(!event.client_id)return R::invalid;
        const auto i=position(event.client_id);
        const bool exists=i<count_&&entries_[i].client_id==event.client_id;
        switch(event.kind){
        case ClientEventKind::enter:
            if(!event.target_channel||!*event.target_channel)return R::invalid;
            if(exists){
                if(entries_[i].channel_id==*event.target_channel)return R::unchanged;
                entries_[i].channel_id=*event.target_channel;return R::updated;
            }
            if(count_==Capacity){incomplete_=true;return R::capacity;}
            std::move_backward(entries_.begin()+i,entries_.begin()+count_,entries_.begin()+count_+1);
            entries_[i]={event.client_id,*event.target_channel};++count_;return R::inserted;
        case ClientEventKind::move:
            if(!event.target_channel||!*event.target_channel)return R::invalid;
            if(!exists){incomplete_=true;return R::missing;}
            if(entries_[i].channel_id==*event.target_channel)return R::unchanged;
            entries_[i].channel_id=*event.target_channel;return R::updated;
        case ClientEventKind::leave:
            if(!exists)return R::unchanged;
            std::move(entries_.begin()+i+1,entries_.begin()+count_,entries_.begin()+i);
            entries_[--count_]={};return R::removed;
        }
        return R::invalid;
    }

    // Atomic single-notification batch. Keep the existing single-event
    // API semantics; this stricter path refuses updates to an incomplete
    // cache until resync. Snapshot cost is O(Capacity) temporary storage.
    [[nodiscard]] ClientCacheResult apply_batch(std::uint64_t epoch,
        std::span<const ClientEventView> events) noexcept
    {
        using R=ClientCacheResult;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(incomplete_)return R::invalid;
        if(events.empty()||events.size()>command_row_limit){incomplete_=true;return R::invalid;}
        auto staged=*this;
        R result=R::unchanged;
        for(std::size_t i=0;i<events.size();++i){
            if(events[i].kind!=events.front().kind){incomplete_=true;return R::invalid;}
            for(std::size_t j=0;j<i;++j)
                if(events[i].client_id==events[j].client_id){incomplete_=true;return R::invalid;}
            const auto status=staged.apply(epoch,events[i]);
            if(status==R::invalid||status==R::capacity||status==R::missing||status==R::stale_epoch){
                incomplete_=true;return status;
            }
            if(status!=R::unchanged)result=status;
        }
        *this=staged;return result;
    }
    // Managed Book removes all visible clients from an unsubscribed
    // channel. Call only for an admitted channel-unsubscribe event.
    [[nodiscard]] std::optional<std::size_t> unsubscribe(std::uint64_t epoch,std::uint64_t channel) noexcept
    {
        if(!active_||epoch!=epoch_||channel==0)return std::nullopt;
        const auto last=entries_.begin()+count_;
        const auto end=std::remove_if(entries_.begin(),last,
            [channel](const VisibleClient& client){return client.channel_id==channel;});
        const auto removed=static_cast<std::size_t>(last-end);
        std::fill(end,last,VisibleClient{});
        count_-=removed;return removed;
    }
private:
    [[nodiscard]] std::size_t position(std::uint16_t id) const noexcept
    {
        const auto it=std::lower_bound(entries_.begin(),entries_.begin()+count_,id,
            [](const VisibleClient& client,std::uint16_t key){return client.client_id<key;});
        return static_cast<std::size_t>(it-entries_.begin());
    }
    std::array<VisibleClient,Capacity> entries_{};
    std::size_t count_=0;
    std::uint64_t epoch_=0;
    bool active_=false,incomplete_=false;
};
} // namespace mssv::ts
#endif
