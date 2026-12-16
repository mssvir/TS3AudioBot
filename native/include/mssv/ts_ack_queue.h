// Licensed under the Open Software License v. 3.0.
#ifndef MSSV_TS_ACK_QUEUE_H
#define MSSV_TS_ACK_QUEUE_H
#include "mssv/ts_command_receive.h"
#include "mssv/ts_reliable_send.h"
#include <limits>

namespace mssv::ts {
enum class AckEnqueue { queued,duplicate,ignored,stale_epoch,failed };
enum class AckStage { idle,staged,busy,stale_epoch,failed };
// Pending requests only; a staged ACK is owned by ReliableCommandSender.
// Serialized epoch-bound FIFO with duplicate coalescing, fixed storage
// and fail-closed overflow/deadline. Caller must close the entire session
// on failed, maintain the peer binding and drive the sender poll.
// ACK requests come exclusively from authenticated command receive.
template<std::size_t Capacity=128>
class AckQueue final {
    static_assert(Capacity>0&&Capacity<=256);
public:
    static constexpr std::uint64_t lifetime_ms=30000;
    [[nodiscard]] bool begin(std::uint64_t epoch,std::uint64_t now) noexcept
    {
        if(active_||epoch<=epoch_||now<last_now_||!valid_time(now))return false;
        epoch_=epoch;last_now_=now;active_=true;failed_=false;head_=count_=0;return true;
    }
    [[nodiscard]] bool close(std::uint64_t epoch) noexcept
    {
        if(!active_||epoch!=epoch_)return false;
        active_=false;failed_=false;head_=count_=0;return true;
    }
    [[nodiscard]] std::size_t size() const noexcept {return count_;}
    [[nodiscard]] bool failed() const noexcept {return failed_;}
    [[nodiscard]] AckEnqueue enqueue(std::uint64_t epoch,const CommandReceiveInput& input,
        std::uint64_t now) noexcept
    {
        using R=AckEnqueue;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(!observe(now))return R::failed;
        if((input.status!=ReceiveStatus::admitted&&
            input.status!=ReceiveStatus::authenticated_duplicate)||!input.ack_type)
            return R::ignored;
        const auto type=*input.ack_type;
        if(type!=Type::ack&&type!=Type::ack_low)return R::ignored;
        for(std::size_t i=0;i<count_;++i){
            const auto& item=items_[(head_+i)%Capacity];
            if(item.type==type&&item.id==input.ack_id){
                // ACK payload has no generation: do not silently coalesce
                // two distinct fragments sharing a wrapped 16-bit ID.
                if(item.generation!=input.ack_generation){failed_=true;return R::failed;}
                return R::duplicate;
            }
        }
        if(count_==Capacity){failed_=true;return R::failed;}
        items_[(head_+count_)%Capacity]={type,input.ack_id,input.ack_generation,now};
        ++count_;return R::queued;
    }
    template<std::size_t SendCapacity>
    [[nodiscard]] AckStage stage_next(std::uint64_t epoch,std::uint16_t client_id,
        ReliableCommandSender<SendCapacity>& sender,std::uint64_t now) noexcept
    {
        using R=AckStage;
        if(!active_||epoch!=epoch_)return R::stale_epoch;
        if(!observe(now)||!sender.ready()){failed_=true;return R::failed;}
        if(!count_)return R::idle;
        const auto item=items_[head_];
        if(!sender.stage_receive_ack(item.type,client_id,item.id,now)){
            if(!sender.ready()){failed_=true;return R::failed;}
            return R::busy;
        }
        head_=(head_+1)%Capacity;--count_;return R::staged;
    }
    // Oldest queued request deadline, not including the sender's pending
    // datagram/retransmission deadlines. A duplicate never extends it.
    [[nodiscard]] std::optional<std::uint64_t> deadline() const noexcept
    {
        if(!active_||failed_||!count_)return std::nullopt;
        return items_[head_].queued_at+lifetime_ms;
    }
private:
    struct Item {Type type=Type::ack;std::uint16_t id=0;std::uint32_t generation=0;std::uint64_t queued_at=0;};
    static bool valid_time(std::uint64_t now) noexcept
    {return now<=std::numeric_limits<std::uint64_t>::max()-lifetime_ms;}
    bool observe(std::uint64_t now) noexcept
    {
        if(failed_)return false;
        if(!valid_time(now)||now<last_now_||
            (count_&&now-items_[head_].queued_at>=lifetime_ms)){
            failed_=true;return false;
        }
        last_now_=now;return true;
    }
    std::array<Item,Capacity> items_{};
    std::size_t head_=0,count_=0;
    std::uint64_t epoch_=0,last_now_=0;
    bool active_=false,failed_=false;
};
} // namespace mssv::ts
#endif
