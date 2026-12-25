// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
namespace mssv::ts {
// Generic compatibility window for non-wire users. The authenticated
// command path retains its existing allocation-free ReceiveWindow.
class GenerationWindow {
    std::uint32_t mod_,width_,base_=0,generation_=0;
    bool exhausted_=false;
public:
    explicit GenerationWindow(std::uint32_t mod):GenerationWindow(mod,mod/2){}
    GenerationWindow(std::uint32_t mod,std::uint32_t width):mod_(mod),width_(width){
        if(mod<2||!width||width>=mod||mod>static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
            throw std::invalid_argument("invalid generation window");
    }
    std::uint32_t base()const noexcept{return base_;}
    std::uint32_t generation()const noexcept{return generation_;}
    std::uint32_t modulus()const noexcept{return mod_;}
    std::uint32_t width()const noexcept{return width_;}
    bool next_generation(std::uint32_t value)const noexcept{
        return value<mod_&&base_>mod_-width_&&value<base_-(mod_-width_);
    }
    std::optional<std::int64_t> mapped_index(std::uint32_t value)const noexcept{
        if(value>=mod_||exhausted_)return {};
        return static_cast<std::int64_t>(value)-base_+(next_generation(value)?mod_:0);
    }
    std::optional<std::uint32_t> candidate_generation(std::uint32_t value)const noexcept{
        if(value>=mod_||exhausted_||(next_generation(value)&&generation_==std::numeric_limits<std::uint32_t>::max()))return {};
        return generation_+(next_generation(value)?1u:0u);
    }
    bool in_window(std::uint32_t value)const noexcept{
        auto i=mapped_index(value);return i&&*i>=0&&*i<width_&&candidate_generation(value).has_value();
    }
    bool advance(std::uint32_t amount)noexcept{
        if(exhausted_||amount>mod_)return false;
        auto next=static_cast<std::uint64_t>(base_)+amount;
        if(next>=mod_){
            if(generation_==std::numeric_limits<std::uint32_t>::max()){exhausted_=true;return false;}
            ++generation_;
        }
        base_=static_cast<std::uint32_t>(next%mod_);return true;
    }
    bool advance_to_excluded(std::uint32_t value)noexcept{
        if(value>=mod_||exhausted_)return false;
        return value<base_||advance(value-base_+1);
    }
    bool set_and_drag(std::uint32_t value)noexcept{return in_window(value)&&advance_to_excluded(value);}
    void reset()noexcept{base_=generation_=0;exhausted_=false;}
};
enum class ItemSetStatus:unsigned {outside_not_set=0,outside_set=1,in_window_not_set=2,in_window_set=3};
template<class T> class RingQueue {
    static_assert(std::is_nothrow_move_constructible_v<T>,"ring elements must move without throwing");
    GenerationWindow window_;
    std::vector<std::optional<T>> slots_;
    std::size_t head_=0,count_=0;
    std::size_t local(std::size_t i)const noexcept{return (head_+i)%slots_.size();}
    void grow(std::size_t index){
        if(index<slots_.size())return;
        auto capacity=std::min<std::size_t>(window_.width(),std::max(slots_.size()*2,index+1));
        std::vector<std::optional<T>> next(capacity);
        for(std::size_t i=0;i<count_;++i)if(slots_[local(i)])next[i].emplace(std::move(*slots_[local(i)]));
        slots_.swap(next);head_=0;
    }
public:
    RingQueue(std::uint32_t maximum,std::uint32_t mod):window_(mod,maximum),slots_(std::min(16u,maximum)){
        if(maximum>65536)throw std::invalid_argument("ring exceeds native capacity policy");
    }
    std::size_t count()const noexcept{return count_;}
    std::size_t maximum()const noexcept{return window_.width();}
    const GenerationWindow& window()const noexcept{return window_;}
    ItemSetStatus is_set(std::uint32_t value)const noexcept{
        auto index=window_.mapped_index(value);
        if(!index||!window_.candidate_generation(value))return ItemSetStatus::outside_not_set;
        if(*index<0)return ItemSetStatus::outside_set;
        if(*index>=window_.width())return ItemSetStatus::outside_not_set;
        return static_cast<std::size_t>(*index)<count_&&slots_[local(static_cast<std::size_t>(*index))]?
            ItemSetStatus::in_window_set:ItemSetStatus::in_window_not_set;
    }
    bool set(std::uint32_t value,T item){
        if(is_set(value)!=ItemSetStatus::in_window_not_set)return false;
        auto index=static_cast<std::size_t>(*window_.mapped_index(value));
        grow(index);slots_[local(index)].emplace(std::move(item));count_=std::max(count_,index+1);return true;
    }
    const T* peek(std::size_t index)const noexcept{
        if(index>=count_)return nullptr;
        const auto& item=slots_[local(index)];return item?&*item:nullptr;
    }
    std::optional<T> dequeue()noexcept{
        if(!peek(0)||!window_.advance(1))return {};
        std::optional<T> result(std::move(*slots_[head_]));
        slots_[head_].reset();head_=(head_+1)%slots_.size();--count_;return result;
    }
    void clear()noexcept{
        for(auto& slot:slots_)slot.reset();
        head_=count_=0;window_.reset();
    }
};
}
